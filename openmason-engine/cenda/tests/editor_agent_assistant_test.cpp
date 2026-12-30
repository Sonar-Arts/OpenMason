// The assistant without its panel (apps/editor/src/assistant): what it sends and does, against a server in this program that says what a test tells it to.
// fixtures/editor/agent/assistant_requests.json: what the Java editor sent in the same conversation; never record it from here.

#include "editor_agent_test.hpp"

#include "agent/guide.hpp"
#include "assistant/assistant.hpp"
#include "assistant/libalex.hpp"
#include "assistant/markdown.hpp"
#include "assistant/text.hpp"
#include "core/embedded.hpp"

#include <httplib.h>

#ifdef MASON_EDITOR_PAINT
#include "mason/paint.h"
#include "uidoc/paint_objects.hpp"
#endif

#include <algorithm>
#include <chrono>
#include <fstream>
#include <functional>
#include <thread>

using namespace agent_test;
using namespace mason::editor::assistant;

namespace {

bool soon(const std::function<bool()>& what, int seconds = 5) {
    for (const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(seconds); std::chrono::steady_clock::now() < until;) {
        if (what()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return what();
}

std::string event(const Value& delta, const char* finish = nullptr) {
    return "data: " + compact_json(Object{{"choices", Array{Object{{"index", 0}, {"delta", delta}, {"finish_reason", finish ? Value(finish) : Value()}}}}}) + "\n\n";
}
std::string words(std::string_view text) { return event(Object{{"content", text}}); }
std::string piece(int index, const Value& id, const Value& name, std::string_view arguments) {
    Object call{{"index", index}};
    if (!id.is_null()) call.emplace_back("id", id);
    Object f;
    if (!name.is_null()) f.emplace_back("name", name);
    f.emplace_back("arguments", arguments);
    call.emplace_back("function", std::move(f));
    return event(Object{{"tool_calls", Array{std::move(call)}}});
}
std::string tool(std::string_view name, std::string_view arguments, std::string_view id = "call_x") { return piece(0, id, name, arguments) + event(Object{}, "tool_calls"); }
std::string end(int prompt = 1200) {
    return event(Object{}, "stop") + "data: " + compact_json(Object{{"choices", Array{}}, {"usage", Object{{"prompt_tokens", prompt}, {"completion_tokens", 5}}}}) + "\n\ndata: [DONE]\n\n";
}

// Answers one request after the other with what it was given.
class FakeServer {
public:
    struct Answer {
        std::string body;
        int status = 200;
        enum { whole, breaks, hangs } then = whole;  // breaks: the connection ends in the middle; hangs: nothing more comes, until the client goes
    };
    std::vector<Answer> answers;
    std::string model = "qwen3.8-27b";

    FakeServer() {
        server_.Get("/v1/models", [this](const httplib::Request&, httplib::Response& r) {
            r.set_content(compact_json(Object{{"data", model.empty() ? Array{} : Array{Object{{"id", model}}}}}), "application/json");
        });
        server_.Post("/v1/chat/completions", [this](const httplib::Request& q, httplib::Response& r) {
            Answer a{end()};
            {
                const std::lock_guard lock(mutex_);
                requests_.push_back(q.body);
                key_ = q.get_header_value("Authorization");
                if (at_ < answers.size()) a = answers[at_++];
            }
            r.status = a.status;
            if (a.status != 200) return r.set_content(a.body, "application/json");
            // In small pieces, that end wherever they do.
            r.set_chunked_content_provider("text/event-stream", [this, a, at = std::size_t{0}](std::size_t, httplib::DataSink& sink) mutable {
                if (at < a.body.size()) {
                    const std::size_t n = std::min<std::size_t>(a.then == Answer::hangs ? a.body.size() : 37, a.body.size() - at);
                    at += n;
                    return sink.write(a.body.data() + at - n, n);
                }
                if (a.then == Answer::breaks) return false;
                if (a.then == Answer::hangs && !closing_ && sink.is_writable()) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(2));
                    return true;
                }
                sink.done();
                return true;
            }, [this](bool) { ++gone_; });
        });
        port_ = server_.bind_to_any_port("127.0.0.1");
        thread_ = std::thread([this] { server_.listen_after_bind(); });
        server_.wait_until_ready();
    }
    ~FakeServer() { stop(); }
    void stop() {
        closing_ = true;
        server_.stop();
        if (thread_.joinable()) thread_.join();
    }
    std::string endpoint() const { return "http://127.0.0.1:" + std::to_string(port_) + "/v1"; }
    std::vector<Value> requests() {
        const std::lock_guard lock(mutex_);
        std::vector<Value> out;
        for (const std::string& r : requests_) out.push_back(parse_json(r).value_or(Value()));
        return out;
    }
    std::string first_request() {
        const std::lock_guard lock(mutex_);
        return requests_.empty() ? "" : requests_.front();
    }
    std::string key() {
        const std::lock_guard lock(mutex_);
        return key_;
    }
    int gone() const { return gone_; }  // answers that are over

private:
    httplib::Server server_;
    std::thread thread_;
    std::mutex mutex_;
    std::vector<std::string> requests_;
    std::string key_;
    std::size_t at_ = 0;
    std::atomic<int> gone_ = 0;
    std::atomic<bool> closing_ = false;
    int port_ = 0;
};

ToolBox tools() {
    ToolBox box;
    Pages pages = Pages::knowledge();
    pages.pages.push_back({"stonebreak_conventions", "# Of the game's plugin"});
    box.add(knowledge_tools(std::move(pages)));
    ToolGroup g{"test", "For a test", {}};
    const Value none = Object{{"type", "object"}, {"properties", Object{}}};
    g.tools.push_back({"model_open", "Opens", none, [](const Value& a) -> Reply { return Object{{"opened", a["path"]}}; }});
    g.tools.push_back({"get_picture", "A picture", none, [](const Value&) { return Reply(Picture{"png"}, Object{{"w", 1}}); }});
    g.tools.push_back({"part_breaks", "Fails", none, [](const Value&) -> Reply { throw Refusal("No part 'x'."); }});
    g.tools.push_back({"get_long", "Long", none, [](const Value&) { return Reply::words(std::string(kLongestResult + 5, 'x')); }});
    box.add(std::move(g));
    return box;
}

// An assistant with everything around it.
struct Bench {
    FakeServer server;
    Headless around;
    ToolBox box = tools();
    Settings settings;
    std::optional<Assistant> assistant;

    explicit Bench(std::vector<FakeServer::Answer> answers, const std::string& name = "assistant") : around(name) {
        server.answers = std::move(answers);
        settings.endpoint = server.endpoint();
        settings.key = "secret";
        assistant.emplace(Assistant::Around{&box, [this] { return settings; },
                                            [] { return PromptFacts{.open_file = "Untitled Block", .game = "Stonebreak (namespace stonebreak)", .script_tool = "run_python_script"}; }, around.home / "chats"});
    }
    ~Bench() { assistant.reset(); }  // before the server

    void say(const std::string& text) {
        assistant->send(text);
        CHECK(soon([&] { return !assistant->busy(); }));
    }
    std::vector<MessagePtr> messages() const { return assistant->chat()->messages(); }
    const Message& last() const { return *(kept_ = messages()).back(); }

private:
    mutable std::vector<MessagePtr> kept_;
};

// ---- The parts

void test_text() {
    CHECK(utf16_length("aß→🚀") == 5 && first_units("aß→🚀b", 4) == "aß→" && last_units("a🚀bc", 3) == "bc" && last_units("a🚀bc", 4) == "🚀bc");
    CHECK(trimmed(" \n a b\t") == "a b" && blank(" \n") && !blank("x"));
    CHECK(grouped(0) == "0" && grouped(999) == "999" && grouped(262144) == "262,144" && grouped(1048576) == "1,048,576");
    CHECK(ascii("a → b — “c” … ≥ ✓ ü 🚀") == "a -> b - \"c\" ... >= [ok] ? ??");
    CHECK(clipped("abcdef", 6) == "abcdef" && clipped("abcdef", 4) == "abcd …[+2 chars]");
}

void test_markdown() {
    using K = Block::Kind;
    const auto kinds = [](std::string_view text) {
        std::string out;
        for (const Block& b : parse_markdown(text)) out += "phbc"[static_cast<int>(b.kind)];
        return out;
    };
    CHECK(kinds("one\ntwo\n\nthree") == "pp" && kinds("  \n ").empty() && kinds("text\n```\ncode line") == "pc");
    CHECK(kinds("## Plan\n- first\n- second **bold** step\n2. numbered\n#no\n1234. no") == "hbbbp");
    const auto said = [](const Block& b) {  // its spans
        std::string out;
        for (const Span& p : b.spans) out += (out.empty() ? "" : "|") + std::string(p.bold ? "*" : p.code ? "`" : "") + p.text;
        return out;
    };
    const auto list = parse_markdown("### T\n    - deep\n12. twelve");
    CHECK(list[0].level == 3 && list[1].level == 2 && list[1].marker == "•" && list[2].marker == "12." && said(list[2]) == "twelve");
    CHECK(said(parse_markdown("one\ntwo")[0]) == "one\ntwo");
    CHECK(said(parse_markdown("use `a_b` then **x** y")[0]) == "use |`a_b| then |*x| y");
    CHECK(said(parse_markdown("a ** b ` c")[0]) == "a ** b ` c");
    const auto code = parse_markdown("before\n```python\nprint('hi')\n```\nafter");
    CHECK(code.size() == 3 && code[1].kind == K::code && code[1].language == "python" && code[1].body == "print('hi')");
}

void test_stream() {
    const auto read = [](std::string_view line) { return read_event(line); };
    CHECK(std::get<Words>(read(R"(data: {"choices":[{"delta":{"content":"hello"}}]})").at(0)).text == "hello");
    CHECK(std::get<Reasoning>(read(R"(data: {"choices":[{"delta":{"reasoning_content":"hm"}}]})").at(0)).text == "hm");
    CHECK(ends_stream("data: [DONE]") && !ends_stream("data: {}"));
    for (const char* const none : {": keep-alive", "", "data: {broken json", "data:", "data: [DONE]", "event: x", R"(data: {"choices":[]})"}) CHECK(read(none).empty());
    const auto last = read(R"(data: {"usage":{"prompt_tokens":10,"completion_tokens":5},"choices":[{"delta":{},"finish_reason":"tool_calls"}]})");
    CHECK(last.size() == 2 && std::get<Usage>(last[0]).prompt == 10 && std::get<Finish>(last[1]).reason == "tool_calls");
    CallPieces pieces;
    pieces.add({1, "", "second", "{}"});
    pieces.add({0, "call_1", "first", "{\"a\":"});
    pieces.add({0, "", "", "1}"});
    const auto calls = pieces.calls();
    CHECK(calls.size() == 2 && calls[0].id == "call_1" && calls[0].arguments == "{\"a\":1}" && calls[1].id == "call_1" && calls[1].name == "second");
    CHECK(ModelInfo::of("Qwen3.8-27B").context_tokens == 262'144 && ModelInfo::of("other").context_tokens == 32'768);
}

void test_context() {
    const auto entry = [](const char* role, std::size_t letters) { return Entry{.role = role, .content = std::string(letters, 'x')}; };
    std::vector<Entry> fits_already{entry("system", 400), entry("user", 400), entry("assistant", 400)};
    CHECK(!fit(fits_already, 100'000, 4'000) && fits_already.size() == 3);

    std::vector<Entry> results{entry("system", 1'000)};
    for (int i = 0; i < 30; ++i) results.push_back(entry("user", 2'000)), results.push_back(entry("tool", 20'000));
    CHECK(fit(results, 50'000, 4'000) && results.front().role == "system" && results.back().content.size() == 20'000);
    CHECK(std::ranges::count(results, "[result elided to fit context]", &Entry::content) == 25 && results.size() == 61);

    std::vector<Entry> long_one{entry("system", 2'000)};
    for (int i = 0; i < 100; ++i) long_one.push_back(entry("user", 8'000));
    CHECK(fit(long_one, 20'000, 4'000) && long_one.size() == 9 && long_one.front().role == "system");

    const std::string prompt = system_prompt({.model = "m", .extras = " Be brief. "});
    CHECK(system_prompt({.model = "m", .open_file = "/x/T.omo"}).contains("- Model: m\n- Open model/project: /x/T.omo\n- Game target"));
    CHECK(prompt.starts_with("You are the Open Mason assistant") && prompt.contains("\n\n## Session\n- Model: m\n- Game target: none (a project-only editor"));
    CHECK(prompt.ends_with("- knowledge_search (libalex): not available\n\n## User instructions\nBe brief.\n") && !prompt.contains("Open model/project"));
}

void test_tools() {
    for (const char* const t : {"asset_open", "model_open", "model_new", "ui_close"}) CHECK(kind_of(t) == ToolKind::replaces);
    for (const char* const t : {"model_summary", "asset_list", "get_part", "list_parts", "knowledge", "viewport_camera_set", "anim_get_clip", "bone_list"}) CHECK(kind_of(t) == ToolKind::reads);
    for (const char* const t : {"create_part", "run_python_script", "tex_open_editor", "brand_new_tool", ""}) CHECK(kind_of(t) == ToolKind::changes);

    const ToolBox box = tools();
    const Array specs = offered(box);
    CHECK(specs.size() == 5 && specs[1]["type"].as_string() == "function" && specs[1]["function"]["name"].as_string() == "model_open" && specs[1]["function"]["parameters"].object());
    CHECK(use(box, "model_open", R"({"path":"a"})").text == R"({"opened":"a"})" && use(box, "get_long", " ").text == std::string(kLongestResult, 'x') + " …[truncated 5 chars — request a smaller region/page]");
    const ToolResult picture = use(box, "get_picture", "");
    CHECK(picture.png && *picture.png == "png" && picture.text == "[image captured — shown to the user in the chat pane] {\"w\":1}" && !picture.error);
    const ToolResult refused = use(box, "part_breaks", "{}");
    CHECK(refused.error && refused.text == "Error: No part 'x'.");
    CHECK(use(box, "model_opened", "{}").text == "Error: unknown tool 'model_opened'. Did you mean: [model_open]?" && use(box, "zzz", "{}").text == "Error: unknown tool 'zzz'.");
    CHECK(use(box, "model_open", "{broken").text.starts_with("Error: tool arguments are not valid JSON ("));
}

void test_settings(const fs::path& home) {
    const fs::path file = home / "assistant.properties";
    std::ofstream(file) << "assistant.temperature=0.5\nassistant.approval.mutating=ask\nassistant.max.tool.iterations=nonsense\nother=kept\n";
    SettingsStore store(file);
    Settings s = store.read();
    CHECK(s.temperature == 0.5f && s.changing == Consent::ask && s.tool_rounds == 25 && s.endpoint == "http://localhost:8001/v1" && s.replacing == Consent::ask && s.writes == WritePolicy::ask_risky);
    s.endpoint = "http://127.0.0.1:1/v1", s.replacing = Consent::deny, s.context_tokens = 1000, s.writes = WritePolicy::ask_always, s.temperature = 1;
    store.write(s);
    const std::string text = read_file(file).value_or("");
    for (const char* const line : {"other=kept", "assistant.temperature=1.0", "assistant.approval.requiresauth=DENY", "assistant.context.tokens.override=1000", "mcp.write.policy=ASK_ALWAYS"}) {
        CHECK(text.contains(line));
    }
    CHECK(SettingsStore(file).read().endpoint == s.endpoint);
}

// What the words are painted with (mason/paint.h): how many lines a text takes, eleven letters in each.
#ifdef MASON_EDITOR_PAINT
void test_paragraphs() {
    const auto face = uidoc::typeface_from(*embedded_file("/fonts/JetBrainsMono-Regular.ttf"));
    const mp_object* const faces[] = {face->get()};
    const uidoc::PaintObject fonts(mp_fonts_create(faces, 1));
    CHECK(fonts.get() && !mp_fonts_create(nullptr, 0));
    const auto height = [&](std::string_view text) {
        const mp_text_span spans[] = {{"", 0, 14, 0xffffffffu, 0, 0}, {text.data(), static_cast<int32_t>(text.size()), 14, 0xffffffffu, 0xff000000u, 1}};
        const uidoc::PaintObject p(mp_paragraph_create(fonts.get(), spans, 2, 96));
        CHECK(p.get());
        return mp_paragraph_height(p.get());
    };
    const float one = height("a");
    CHECK(one > 14 && one < 24 && height("") == one);
    const auto lines = [&](std::string_view text) { return static_cast<int>(std::lround(height(text) / one)); };
    CHECK(lines("12345678901") == 1 && lines("123456789012") == 2 && lines("a\nb") == 2 && lines("a\nb\n") == 3);
    CHECK(lines("xxx aaaaaa/bb cc") == 2 && lines("xxx aaaaaa-bb cc") == 2);  // where a line may end
    CHECK(lines("xxx aaaaaa.bb cc") == 3 && lines("xxx aaaaaa_bb cc") == 3);
    CHECK(lines("日本語 é → 🚀\t|") >= 1);

    // Ink where the text is, the ground of its span behind it.
    const uidoc::RasterSurface s(96, 40);
    const mp_text_span span{"ab", 2, 14, 0xffffffffu, 0xff204060u, 0};
    const uidoc::PaintObject p(mp_paragraph_create(fonts.get(), &span, 1, 96));
    mp_draw_paragraph(&s.get(), p.get(), 0, 0);
    int ink = 0, ground = 0;
    for (int y = 0; y < 40; ++y) {
        for (int x = 0; x < 96; ++x) ink += s.color(x, y) == 0xffffffffu, ground += s.color(x, y) == 0xff204060u;
    }
    CHECK(ink > 5 && ground > 60 && s.color(40, 8) == 0);
    mp_draw_paragraph(&s.get(), fonts.get(), 0, 0);  // which is none
    CHECK(mp_paragraph_height(nullptr) == 0);
}
#endif

// ---- Conversations

// The same as the Java editor sent, to the byte.
void test_requests() {
    const Value recorded = parse_json(read_file(fixtures() / "assistant_requests.json").value_or("")).value_or(Value());
    const Array* const want = recorded["requests"].array();
    CHECK(want && want->size() == 3);
    if (!want) return;
    std::string calls = words("I will look at the model first.") + ": keep-alive\n\n";
    calls += piece(0, "call_0", "knowledge", "") + piece(0, {}, {}, "{\"top") + piece(0, {}, {}, "ic\": \"none\"}");
    calls += piece(1, "call_1", "no_such_tool", "{\"a\": 1}") + event(Object{}, "tool_calls");
    Bench b({{calls + "data: [DONE]\n\n"}, {words("Done → “ok”.\n\t\\ ü 🚀 /x/ \x01") + end(5400)}, {words("**Yes** — \"really\"\n") + end()}}, "assistant-requests");
    b.say(" record it, please: \"now\" <later>\n");
    b.say("Really");
    const auto got = b.server.requests();
    CHECK(got.size() == want->size() && b.server.key() == "Bearer secret");
    for (std::size_t i = 0; i < std::min(got.size(), want->size()); ++i) {
        Value mine = got[i];
        CHECK(mine["tools"].array() && mine["tools"].array()->size() == 5 && mine["tool_choice"].as_string() == "auto");
        mine.erase("tools");
        Value& prompt = mine.find("messages")->array()->front();
        CHECK(prompt["content"].as_string() == recorded["prompt"].as_string());
        prompt.set("content", "(prompt)");
        if (compact_json(mine) != compact_json((*want)[i])) {
            ++failures;
            std::fprintf(stderr, "request %zu\n  java %s\n  here %s\n", i, compact_json((*want)[i]).c_str(), compact_json(mine).c_str());
        }
    }
    CHECK(b.server.first_request().starts_with(R"({"model":"qwen3.8-27b","temperature":0.7,"messages":[{"role":"system")") && b.server.first_request().ends_with(R"("tool_choice":"auto","stream":true,"stream_options":{"include_usage":true}})"));

    const auto all = b.messages();
    CHECK(all.size() == 7 && all[0]->text == "record it, please: \"now\" <later>" && all[1]->calls.size() == 2 && all[2]->role == Role::tool);
    CHECK(all[1]->calls[0].status == CallStatus::error && all[1]->calls[1].result == all[3]->text && all[3]->call_id == "call_1");
    CHECK(b.assistant->chat()->prompt_tokens() == 1200 && b.assistant->context_limit() == 262'144);
}

void test_approval() {
    const auto open = [] { return FakeServer::Answer{tool("model_open", "{\"path\":\"a\"}")}; };
    Bench b({open(), {words("No?") + end()}, open(), open(), {words("Open.") + end()}, open(), {end()}}, "assistant-approval");
    Assistant& a = *b.assistant;
    a.send("open it");
    CHECK(soon([&] { return a.question().has_value(); }) && a.question()->tool == "model_open" && a.question()->arguments == "{\"path\":\"a\"}");
    CHECK(b.last().calls[0].status == CallStatus::awaiting_approval && a.busy());
    a.answer(false, true);
    CHECK(soon([&] { return !a.busy(); }) && b.last().text == "No?" && b.messages()[1]->calls[0].status == CallStatus::denied && b.messages()[1]->calls[0].result == "Denied by the user");

    a.send("again");
    CHECK(soon([&] { return a.question().has_value(); }));
    a.answer(true, true);  // and the second time without a question
    CHECK(soon([&] { return !a.busy(); }) && b.last().text == "Open." && b.messages()[5]->calls[0].result == "{\"opened\":\"a\"}");

    a.begin_new();  // which asks again
    a.send("once more");
    CHECK(soon([&] { return a.question().has_value(); }));
    a.cancel();
    CHECK(soon([&] { return !a.busy(); }) && b.messages()[1]->calls[0].status == CallStatus::denied);

    Bench c({{tool("knowledge", "{}")}, {end()}}, "assistant-deny");
    c.settings.reading = Consent::deny;
    c.say("read");
    CHECK(c.messages()[1]->calls[0].result == "Denied by user policy (READ_ONLY tools are disabled)");
}

void test_errors() {
    using A = FakeServer::Answer;
    Bench b({{R"({"error":{"message":"Too long."}})", 400}, {std::string(400, 'x'), 500}, {words("This will not"), 200, A::breaks}, {words("cut") + event(Object{}, "length")},
             {words("Half a sen"), 200, A::hangs}, {tool("knowledge", "{}")}},
            "assistant-errors");
    b.say("1");
    CHECK(b.last().notice == "[stream error: HTTP 400: Too long.]");
    b.say("2");
    CHECK(b.last().notice == "[stream error: HTTP 500: " + std::string(300, 'x') + "…]");
    b.say("3");
    CHECK(b.last().text == "This will not" && b.last().notice.value_or("").starts_with("[stream error: "));
    b.say("4");
    CHECK(b.last().text == "cut" && b.last().notice == "[output truncated by max tokens]");

    b.assistant->send("5");
    CHECK(soon([&] { return b.last().text == "Half a sen"; }));
    const int gone = b.server.gone();
    b.assistant->cancel();
    CHECK(soon([&] { return !b.assistant->busy(); }, 2) && b.last().notice == "[cancelled]");
    CHECK(soon([&] { return b.server.gone() > gone; }));  // the server heard of it

    b.settings.tool_rounds = 1;
    b.say("6");
    CHECK(b.last().notice == "tool-iteration budget exhausted — asking the model to wrap up");
    b.server.model.clear();
    b.say("7");
    CHECK(b.last().notice.value_or("").contains("(no models served) — start the LLM server"));
    CHECK(!b.assistant->last_probe().online && b.assistant->last_probe().error == "no models served");
    b.server.stop();
    b.say("8");
    CHECK(b.last().notice.value_or("").starts_with("LLM server unreachable at http://127.0.0.1:"));

    for (const char* const none : {"", "nonsense", "ftp://x", "http://"}) {
        try {
            (void)Server(none, "").models();
            CHECK(false);
        } catch (const ServerError& e) {
            CHECK(std::string_view(e.what()).size() > 10);
        }
    }
}

void test_ends_while_busy() {
    // Closing the editor waits for nobody.
    const auto begun = std::chrono::steady_clock::now();
    {
        Bench b({{words("..."), 200, FakeServer::Answer::hangs}}, "assistant-end");
        b.assistant->send("wait");
        CHECK(soon([&] { return b.messages().size() == 2; }));
    }
    {
        Bench b({{tool("model_open", "{}")}}, "assistant-end-question");
        b.assistant->send("wait");
        CHECK(soon([&] { return b.assistant->question().has_value(); }));
    }
    CHECK(std::chrono::steady_clock::now() - begun < std::chrono::seconds(3));
}

void test_compaction() {
    Bench b({{words("A door.") + end(30'000)}, {words("- Goal: a door") + end()}, {words("Yes.") + end(500)}, {words("- short") + end()}}, "assistant-compact");
    b.settings.context_tokens = 32'768;
    b.say("make a door");
    b.say("and a handle");  // too full: a summary first, then the answer
    const auto all = b.messages();
    CHECK(all.size() == 4 && all[0]->role == Role::system && all[0]->text == "Compacted summary of the earlier conversation (auto, context was 30,000 tokens):\n- Goal: a door");
    CHECK(all[1]->notice == "context compacted — earlier messages replaced by a summary" && all[2]->text == "and a handle" && all[3]->text == "Yes.");
    const auto sent = b.server.requests();
    CHECK(sent.size() == 3 && !sent[1].find("tools") && sent[1]["temperature"].as_number(0) == 0.2);
    CHECK(sent[1]["messages"].array()->front()["content"].as_string().ends_with("Use terse markdown bullets.\n\nUSER: make a door\nASSISTANT: A door.\nUSER: and a handle\n"));
    CHECK(sent[2]["messages"].array()->size() == 3);

    // Both conversations are kept, each in its file.
    const auto files = b.assistant->files().list();
    CHECK(files.size() == 2 && b.assistant->files().load(files[1])->messages().size() + b.assistant->files().load(files[0])->messages().size() == 7);

    b.assistant->compact();
    CHECK(soon([&] { return !b.assistant->busy(); }) && b.messages().size() == 2 && b.messages()[0]->text.contains("(requested with /compact):\n- short"));
    b.assistant->begin_new();
    b.assistant->compact();
    CHECK(soon([&] { return !b.assistant->busy(); }) && b.last().notice == "nothing to compact yet");
}

// A chat of the Java editor, read and written: the same bytes.
void test_chats(const fs::path& home) {
    const fs::path folder = home / "chats";
    fs::create_directories(folder);
    const std::string java = read_file(fixtures() / "assistant_chat.json").value_or("");
    CHECK(!java.empty());
    std::ofstream(folder / "20261229-101112.json", std::ios::binary) << java;
    ChatFiles files(folder);
    const auto chat = files.load("20261229-101112.json");
    CHECK(chat->model() == "qwen3.8-27b" && chat->messages().size() >= 4);
    fs::remove(folder / "20261229-101112.json");
    files.save(*chat);
    CHECK(files.list() == std::vector{std::string("20261229-101112.json")});
    CHECK(read_file(folder / "20261229-101112.json") == java);

    Chat fresh;
    files.save(fresh);
    CHECK(files.list().size() == 1);  // an empty one is not kept
    fresh.add(Message::of(Role::user, "hello"));
    files.save(fresh);
    Chat other;
    other.add(Message::of(Role::user, "in the same second"));
    files.save(other);
    files.save(fresh);
    CHECK(files.list().size() == 3);  // neither took the other's
    std::ofstream(folder / "1.json") << "{broken";
    try {
        (void)files.load("1.json");
        CHECK(false);
    } catch (const std::exception&) {
    }
}

// ---- libalex

#ifndef _WIN32
void test_libalex(const fs::path& home) {
    CHECK(!find_libalex(home));
    fs::create_directories(home / ".pi/agent");
    std::ofstream(home / ".claude.json") << R"({"mcpServers":{"libalex":{"command":"lib","args":["-x","serve"]}}})";
    CHECK(find_libalex(home) == std::vector<std::string>({"lib", "-x", "serve"}));
    std::ofstream(home / ".pi/agent/libalex.json") << R"({"command":"other"})";
    CHECK(find_libalex(home) == std::vector{std::string("other")});
    std::ofstream(home / ".pi/agent/libalex.json") << R"({"command":"other","args":[1]})";
    CHECK(find_libalex(home)->front() == "lib");  // that one is no command

    // A server that speaks as much of the protocol as is asked of it. What it was asked goes to `log`.
    const fs::path log = home / "asked";
    const std::string script = "echo starting >&2; echo noise; while read -r line; do echo \"$line\" >> '" + to_utf8(log) +
                               "'; id=$(echo \"$line\" | sed -n 's/.*\"id\":\\([0-9]*\\).*/\\1/p'); case \"$line\" in "
                               "*initialize\\\"*) echo '{\"jsonrpc\":\"2.0\",\"id\":'$id',\"result\":{}}';; "
                               "*bad*) echo '{\"id\":'$id',\"error\":{\"message\":\"no such collection\"}}';; "
                               "*quiet*) ;; *leave*) echo gone >&2; exit 3;; "
                               "*recall*) echo '{\"id\":'$id',\"result\":{\"content\":[{\"type\":\"text\",\"text\":\"Doors [1]\"},{\"type\":\"text\",\"text\":\"Hinges [2]\"}]}}';; esac; done";
    Libalex library({"sh", "-c", script}, {std::chrono::milliseconds(3000), std::chrono::milliseconds(150), std::chrono::milliseconds(60'000)});
    const auto refused = [&](const std::string& query) {
        try {
            return library.recall(query, "", 5);
        } catch (const std::exception& e) {
            return std::string("! ") + e.what();
        }
    };
    CHECK(library.recall("doors", "oak", 50) == "Doors [1]\nHinges [2]");
    CHECK(refused("bad") == "! libalex error: no such collection");
    CHECK(refused("quiet") == "! libalex call timed out after 0s | stderr: starting");
    CHECK(refused("leave") == "! libalex closed");
    CHECK(refused("doors") == "Doors [1]\nHinges [2]");  // started again
    const std::string asked = read_file(log).value_or("");
    CHECK(asked.starts_with(R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2024-11-05","capabilities":{},"clientInfo":{"name":"open-mason","version":"1.0"}}})"));
    CHECK(asked.contains(R"({"jsonrpc":"2.0","method":"notifications/initialized"})"));
    CHECK(asked.contains(R"({"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"libalex_recall","arguments":{"query":"doors","collection":"oak","k":10}}})"));

    ToolBox box;
    box.add(knowledge_tools(Pages::knowledge(), [&](const std::string& q, const std::string& c, int most) { return library.recall(q, c, most); }));
    CHECK(call(box, "knowledge_search", Object{{"query", "doors"}})["value"].as_string() == "Doors [1]\nHinges [2]");

    Libalex missing({"/nowhere/libalex"});
    try {
        missing.recall("x", "", 1);
        CHECK(false);
    } catch (const std::exception& e) {
        CHECK(std::string_view(e.what()).starts_with("libalex is configured but failed to start: Cannot run program \"/nowhere/libalex\""));
    }
    library.close();
    CHECK(refused("doors") == "! libalex closed");
}
#endif

}  // namespace

int main() {
    test_text();
    test_markdown();
    test_stream();
    test_context();
    test_tools();
#ifdef MASON_EDITOR_PAINT
    test_paragraphs();
#endif
    {
        const Headless h("assistant-parts");
        test_settings(h.home);
        test_chats(h.home);
#ifndef _WIN32
        test_libalex(h.home);
#endif
    }
    test_requests();
    test_approval();
    test_errors();
    test_ends_while_busy();
    test_compaction();
    std::printf("%d failures\n", failures.load());
    return failures == 0 ? 0 : 1;
}
