// What every tool of agents stands on: the contract, arguments, the editor's thread, where files may go, the protocol and its transport.

#include "editor_agent_test.hpp"

#include "agent/args.hpp"
#include "agent/base64.hpp"
#include "agent/guide.hpp"
#include "agent/http_server.hpp"

#include <httplib.h>

#include <fstream>

using namespace agent_test;

namespace {

template <typename F>
std::string refusal(F f) {
    try {
        f();
    } catch (const std::exception& e) {
        return e.what();
    }
    return {};
}

ToolBox small_box() {
    ToolBox box;
    box.add(knowledge_tools(Pages::knowledge()));
    ToolGroup g{"test", "For a test", {}};
    const Value none = Object{{"type", "object"}, {"properties", Object{}}};
    g.tools.push_back({"echo", "Says it again", Object{{"type", "object"}, {"properties", Object{{"text", Object{{"type", "string"}}}}}, {"required", Array{"text"}}},
                       [](const Value& a) -> Reply { return Object{{"text", need_text(a, "text")}}; }});
    g.tools.push_back({"words", "Words", none, [](const Value&) { return Reply::words("a \"b\""); }});
    g.tools.push_back({"picture", "A picture", none, [](const Value&) { return Reply(Picture{"png"}, Object{{"w", 1}}); }});
    g.tools.push_back({"breaks", "Fails", none, [](const Value&) -> Reply { throw std::runtime_error("broken"); }});
    box.add(std::move(g));
    return box;
}

Value ask(Router& r, std::string_view method, Value params, const std::string& session = {}, bool* changed = nullptr) {
    const auto out = r.handle(compact_json(Object{{"jsonrpc", "2.0"}, {"id", 7}, {"method", method}, {"params", std::move(params)}}), session);
    if (changed) *changed = out.list_changed;
    return parse_json(out.response).value_or(Value());
}

void test_contract() {
    // Every group of the Java editor, with all of its tools: a tool that goes, comes or changes its name is a change of the contract.
    std::size_t tools = 0;
    for (const char* const id : {"core.save", "core.projects", "core.model-files", "core.model", "core.bones", "core.skin", "core.attachments", "core.viewport", "core.scene", "core.inspection",
                                 "core.knowledge", "core.meta", "ui", "texture.editor", "texture.faces", "animation", "scripting.run", "scripting.library", "particles", "character", "animgraph"}) {
        const ToolGroup g = contract_group(id);
        CHECK(g.id == id && !g.summary.empty() && !g.tools.empty());
        for (const Tool& t : g.tools) CHECK(!t.description.empty() && t.schema["type"].as_string() == "object");
        tools += g.tools.size();
    }
    CHECK(tools == 213);
    CHECK(!refusal([] { contract_group("nothing"); }).empty());
    ToolBox box;
    CHECK(refusal([&] { box.add(contract_group("core.save")); }).contains("save_targets"));  // nothing runs it
}

void test_values() {
    CHECK(compact_json(Object{{"a", 1}, {"b", exact(0.1f)}, {"c", Array{Value(), true, "x\n"}}}) == R"({"a":1,"b":0.1,"c":[null,true,"x\n"]})");
    CHECK(base64("") == "" && base64("a") == "YQ==" && base64("ab") == "YWI=" && base64("abc") == "YWJj");
    const Value a = Object{{"n", 2.9}, {"s", " "}, {"v", Array{1, 2, 3}}, {"w", Array{1, "2"}}, {"f", false}};
    CHECK(need_int(a, "n") == 2 && !text_of(a, "s") && need_vec3(a, "v")[2] == 3 && !flag_or(a, "f", true) && int_or(a, "no", 5) == 5);
    CHECK(refusal([&] { need_text(a, "s"); }) == "Missing required string argument: s");
    CHECK(refusal([&] { ints_of(a, "w"); }) == "w[1] is not a number");
    CHECK(refusal([&] { need_vec3(a, "w"); }) == "w must be a [x,y,z] number array");
    const std::vector<std::string> known{"body", "head"};
    CHECK(std::string(unknown_entity("part", "bdy", known, "list_parts").what()) == "No part 'bdy'. Did you mean 'body'? Known parts: body, head. (call list_parts; names are case-sensitive)");
    CHECK(std::string(unknown_entity("part", "x", {}, "list_parts").what()) == "No part 'x'. None exist yet. (call list_parts; names are case-sensitive)");
}

void test_main_thread() {
    MainThread main;
    CHECK(main.run([] { return 4; }) == 4);  // on it already
    int seen = 0;
    std::string late, thrown;
    std::atomic<bool> done = false;
    std::thread other([&] {
        late = refusal([&] { main.run([&] { seen = -1; }, std::chrono::milliseconds(5)); });
        seen = main.run([] { return 9; });
        thrown = refusal([&] { main.run([] { throw Refusal("no"); }); });
        done = true;
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(60));
    while (!done) main.pump();
    other.join();
    CHECK(late == "Operation timed out on main thread" && seen == 9 && thrown == "no");
    std::thread waits([&] { thrown = refusal([&] { main.run([] {}); }); });
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    main.close();
    waits.join();
    CHECK(thrown == "Open Mason is closing");
}

void test_prompts() {
    ApprovalGate gate;
    CHECK(!confirm(nullptr, {}, 1).value()["opened"].as_bool(true));
    std::optional<Value> first, second;
    std::thread asks([&] { first = confirm(&gate, {"model_open", "May I?", {}}, 5); });
    while (!gate.pending()) std::this_thread::yield();
    second = confirm(&gate, {}, 1);
    CHECK(second && (*second)["reason"].as_string() == "busy");
    CHECK(gate.pending()->question.title == "May I?");
    gate.answer(Decision::approved);
    asks.join();
    CHECK(!first);  // it may
    CHECK((*confirm(&gate, {}, 1))["reason"].as_string() == "timeout");
    gate.close();
    CHECK((*confirm(&gate, {}, 1))["reason"].as_string() == "user_declined");
}

void test_files() {
    Headless h("files");
    const WriteSandbox& box = h.files.sandbox();
    const WriteKind& omo = core_write_kind("omo");
    CHECK(box.resolve(omo, "a").path == h.project() / "a.omo");
    CHECK(box.resolve(core_write_kind("omsc"), "a").path == h.project() / "Scenes/a.omsc");
    CHECK(box.resolve(core_write_kind("omsc"), "b/a").path == h.project() / "b/a.omsc");
    CHECK(box.resolve(omo, "Exports:x/y.omo").path == h.home / ".openmason/exports/x/y.omo");
    CHECK(refusal([&] { box.resolve(omo, "../../a.omo"); }).starts_with("path_outside_sandbox: "));
    CHECK(refusal([&] { box.resolve(omo, "/etc/a.omo"); }).starts_with("path_outside_sandbox: "));
    CHECK(refusal([&] { box.resolve(omo, "a.png"); }) == "wrong_extension: a.png must end in .omo for a omo write");
    CHECK(refusal([&] { box.resolve(omo, "target:a"); }).starts_with("root_unavailable: the target root"));
#ifndef _WIN32
    fs::create_directories(h.home / "outside");
    fs::create_directory_symlink(h.home / "outside", h.project() / "link");
    CHECK(refusal([&] { box.resolve(omo, "link/a.omo"); }).starts_with("path_outside_sandbox: "));  // not through a link either
#endif
    const auto write = [](const fs::path& p) { return write_file(p, "x"); };
    const WriteOutcome made = h.files.save({.kind = omo, .path = "sub/a"}, write);
    CHECK(made.ok && made.root == "project" && made.overwritten == false && fs::exists(h.project() / "sub/a.omo"));
    CHECK(h.files.save({.kind = omo, .path = "sub/a"}, write).overwritten == true);
    h.policy = WritePolicy::ask_never_in_project;
    CHECK(refusal([&] { h.files.save({.kind = omo, .path = "sub/a"}, write); }).starts_with("file_exists: "));
    CHECK(h.files.save({.kind = omo, .path = "sub/a", .overwrite = true}, write).ok);
    CHECK(h.files.save({.kind = omo, .path = "b"}, [](const fs::path&) { return false; }).reason == "write_failed");
    CHECK(h.files.save_in_place({}, write).reason == "no_current_path");
    CHECK(box.existing("sub/a.omo") == h.project() / "sub/a.omo" && refusal([&] { box.existing("no.omo"); }) == "no_such_file: no.omo");
    CHECK(clean_file_name("..a/b:c", "x") == "a_b_c" && clean_file_name(" ", "x") == "x" && refusal([] { plain_file_name("a/b"); }).starts_with("file name must be"));
    CHECK(write_policy("never-ask") == WritePolicy::never_ask && write_policy("?") == WritePolicy::ask_risky);
}

void test_router() {
    const ToolBox box = small_box();
    Router r(box);
    CHECK(ask(r, "initialize", Object{{"protocolVersion", "1999"}})["result"]["protocolVersion"].as_string() == "2025-06-18");
    CHECK(r.handle(R"({"jsonrpc":"2.0","method":"notifications/initialized"})", "").response.empty());
    CHECK(ask(r, "no/such", {})["error"]["code"].as_integer(0) == -32601);
    CHECK(parse_json(r.handle("{", "").response)->at_pointer("/error/code").as_integer(0) == -32700);
    const auto text = [&](std::string_view tool, Value args) {
        const Value a = ask(r, "tools/call", Object{{"name", tool}, {"arguments", std::move(args)}});
        return std::pair(a.at_pointer("/result/content/0/text").as_string(), a.at_pointer("/result/isError").as_bool(false));
    };
    CHECK(text("echo", Object{{"text", "x"}}) == std::pair(std::string(R"({"text":"x"})"), false));
    CHECK(text("echo", Object{}) == std::pair(std::string("Missing required string argument: text"), true));
    CHECK(text("words", {}).first == "a \"b\"" && text("breaks", {}) == std::pair(std::string("broken"), true));
    CHECK(ask(r, "tools/call", Object{{"name", "picture"}}).at_pointer("/result/content/0/data").as_string() == "cG5n");
    CHECK(ask(r, "tools/call", Object{{"name", "picture"}}).at_pointer("/result/content/1/text").as_string() == R"({"w":1})");
    CHECK(text("tool_call", Object{{"name", "echo"}, {"arguments", Object{{"text", "y"}}}}).first == R"({"text":"y"})");
    CHECK(text("tool_call", Object{{"name", "run_python_script"}}).first.contains("run_lua_script"));
    CHECK(ask(r, "tools/call", Object{{"name", "run_python_script"}})["error"]["message"].as_string().contains("run_lua_script"));
    // A session lists the core, and what it asks for.
    const auto listed = [&](const std::string& session) { return ask(r, "tools/list", {}, session).at_pointer("/result/tools").array()->size(); };
    const std::size_t before = listed("s");
    bool changed = false;
    ask(r, "tools/call", Object{{"name", "tools_enable"}, {"arguments", Object{{"groups", Array{"test"}}}}}, "s", &changed);
    CHECK(changed && listed("s") == before + 4 && listed("") == before);
}

void test_http() {
    const ToolBox box = small_box();
    Router r(box);
    HttpServer server(r);
    std::string error;
    CHECK(server.start(0, &error));
    HttpServer second(r);
    CHECK(!second.start(server.port(), &error) && error.contains("taken"));

    httplib::Client c("127.0.0.1", server.port());
    const auto post = [&](const std::string& path, std::string_view method, Value params, const httplib::Headers& headers) {
        return c.Post(path, headers, compact_json(Object{{"jsonrpc", "2.0"}, {"id", 1}, {"method", method}, {"params", std::move(params)}}), "application/json");
    };
    const auto opened = post("/mcp?tools=test", "initialize", Object{}, {});
    const std::string session = opened ? opened->get_header_value("Mcp-Session-Id") : "";
    CHECK(opened && opened->status == 200 && session.size() == 36);
    const auto list = post("/mcp", "tools/list", Object{}, {{"Mcp-Session-Id", session}});
    CHECK(list && list->body.contains("\"echo\""));
    const auto note = c.Post("/mcp", R"({"jsonrpc":"2.0","method":"notifications/initialized"})", "application/json");
    CHECK(note && note->status == 202);
    CHECK(c.Get("/mcp")->status == 405 && c.Options("/mcp")->status == 204);

    // Nobody listens: the news comes with the answer. Then somebody does.
    const httplib::Headers events{{"Mcp-Session-Id", session}, {"Accept", "text/event-stream"}};
    const auto call = [&](const char* tool) { return post("/mcp", "tools/call", Object{{"name", tool}, {"arguments", Object{{"groups", Array{"test"}}}}}, events); };
    CHECK(call("tools_disable")->body.starts_with("event: message\ndata: {\"jsonrpc\":\"2.0\",\"method\":\"notifications/tools/list_changed\"}"));
    std::string heard;
    std::mutex mutex;
    std::condition_variable changed;
    std::thread listens([&] {
        httplib::Client l("127.0.0.1", server.port());
        l.set_read_timeout(20);
        l.Get("/mcp", events, [&](const char* data, std::size_t n) {
            const std::lock_guard lock(mutex);
            heard.append(data, n);
            changed.notify_all();
            return true;
        });
    });
    const auto hears = [&](const char* what) {
        std::unique_lock lock(mutex);
        return changed.wait_for(lock, std::chrono::seconds(10), [&] { return heard.contains(what); });
    };
    CHECK(hears(": open"));
    CHECK(call("tools_enable")->body.starts_with("{"));
    CHECK(hears("list_changed"));
    CHECK(c.Delete("/mcp", httplib::Headers{{"Mcp-Session-Id", session}})->status == 200);  // and that ends the stream
    listens.join();
    server.stop();
    CHECK(server.port() == 0);
}

}  // namespace

int main() {
    test_contract();
    test_values();
    test_main_thread();
    test_prompts();
    test_files();
    test_router();
    test_http();
    if (failures) std::fprintf(stderr, "%d failed\n", failures.load());
    return failures ? 1 : 0;
}
