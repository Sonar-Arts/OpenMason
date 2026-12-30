#include "assistant/assistant.hpp"

#include "agent/json_text.hpp"
#include "assistant/text.hpp"
#include "core/log.hpp"

#include <algorithm>
#include <chrono>

namespace mason::editor::assistant {

namespace {

constexpr auto kPatience = std::chrono::minutes(5);  // with a question
constexpr float kSummaryTemperature = 0.2f;

void note(Chat& chat, std::string notice) {
    Message m = Message::of(Role::assistant);
    m.notice = std::move(notice);
    chat.add(std::move(m));
}

long long limit_of(const Settings& s, const std::string& model) { return s.context_tokens > 0 ? s.context_tokens : ModelInfo::of(model).context_tokens; }

}  // namespace

Assistant::Assistant(Around around) : around_(std::move(around)), files_(around_.chats), thread_([this] { run(); }) {}

Assistant::~Assistant() {
    cancel();
    {
        const std::lock_guard lock(mutex_);
        closing_ = true;
        if (stream_) stream_->now();
    }
    changed_.notify_all();
    thread_.join();
}

void Assistant::run() {
    std::unique_lock lock(mutex_);
    for (;;) {
        changed_.wait(lock, [this] { return closing_ || !jobs_.empty(); });
        if (closing_) return;
        const std::function<void()> job = std::move(jobs_.front());
        jobs_.pop_front();
        lock.unlock();
        job();
        lock.lock();
    }
}

void Assistant::enqueue(std::function<void()> job) {
    {
        const std::lock_guard lock(mutex_);
        jobs_.push_back(std::move(job));
    }
    changed_.notify_all();
}

// Work on the conversation that is open now, and then it is saved: the one the work ended with, too.
void Assistant::start(std::function<ChatPtr(const ChatPtr&)> work) {
    busy_ = true;
    enqueue([this, work = std::move(work), chat = chat()] {
        ChatPtr last = chat;
        try {
            last = work(chat);
        } catch (const std::exception& e) {
            log_error("The assistant's turn failed: {}", e.what());
            note(*chat, std::string("internal error: ") + e.what());
        }
        files_.save(*chat);
        if (last != chat) files_.save(*last);
        busy_ = false;
    });
}

// ---- The panel's side

std::shared_ptr<Chat> Assistant::chat() const {
    const std::lock_guard lock(mutex_);
    return chat_;
}

Assistant::Probe Assistant::last_probe() const {
    const std::lock_guard lock(mutex_);
    return probe_;
}

long long Assistant::context_limit() const {
    const std::string model = chat()->model();
    return limit_of(around_.settings(), model.empty() ? last_probe().model : model);
}

void Assistant::send(std::string_view text) {
    if (busy_ || blank(text)) return;
    chat()->add(Message::of(Role::user, std::string(trimmed(text))));
    start([this](const ChatPtr& c) { return turn(c); });
}

void Assistant::compact() {
    if (busy_) return;
    start([this](const ChatPtr& c) {
        const ChatPtr made = shortened(c, "requested with /compact");
        return made ? made : c;
    });
}

void Assistant::cancel() {
    {
        const std::lock_guard lock(mutex_);
        if (stream_) stream_->now();
    }
    answer(false, false);
}

void Assistant::begin_new() {
    cancel();
    const std::lock_guard lock(mutex_);
    chat_ = std::make_shared<Chat>();
    always_.clear();
}

void Assistant::load(const std::string& name) {
    try {
        ChatPtr read = files_.load(name);
        const std::lock_guard lock(mutex_);
        chat_ = std::move(read);
    } catch (const std::exception& e) {
        say(std::string("failed to load chat: ") + e.what());
    }
}

void Assistant::say(std::string notice) { note(*chat(), std::move(notice)); }

void Assistant::probe() {
    {
        const std::lock_guard lock(mutex_);
        if (std::exchange(probing_, true)) return;  // one that waits is enough
    }
    enqueue([this] {
        {
            const std::lock_guard lock(mutex_);
            probing_ = false;
        }
        ask_server();
    });
}

std::optional<Assistant::Question> Assistant::question() const {
    const std::lock_guard lock(mutex_);
    return answer_ ? std::nullopt : question_;
}

void Assistant::answer(bool yes, bool always) {
    {
        const std::lock_guard lock(mutex_);
        if (!question_ || answer_) return;
        if (yes && always) always_.insert(question_->tool);
        answer_ = yes;
    }
    changed_.notify_all();
}

// ---- The assistant's thread

Assistant::Probe Assistant::ask_server() {
    const Settings s = around_.settings();
    Probe p;
    p.error.clear();
    try {
        const std::vector<std::string> models = Server(s.endpoint, s.key).models();
        p.online = !models.empty();
        if (p.online) p.model = models.front();
        else p.error = "no models served";
    } catch (const std::exception& e) {
        p.error = e.what();
    }
    const std::lock_guard lock(mutex_);
    return probe_ = p;
}

void Assistant::stream(const Settings& s, Object body, const std::function<void(const Delta&)>& take, Cancel& cancel) {
    {
        const std::lock_guard lock(mutex_);
        stream_ = &cancel;
        if (closing_) cancel.now();
    }
    struct LetGo {
        Assistant& a;
        ~LetGo() {
            const std::lock_guard lock(a.mutex_);
            a.stream_ = nullptr;
        }
    } const let_go{*this};
    Server(s.endpoint, s.key).stream(std::move(body), take, cancel);
}

Assistant::ChatPtr Assistant::shortened(const ChatPtr& chat, const std::string& why) {
    const Settings s = around_.settings();
    const Probe server = ask_server();
    if (!server.online) return note(*chat, "cannot compact — LLM server unreachable"), nullptr;
    const auto messages = chat->messages();
    if (messages.size() < 2) return note(*chat, "nothing to compact yet"), nullptr;

    std::string summary;
    Cancel cancel;
    try {
        stream(s, Object{{"model", server.model}, {"temperature", agent::exact(kSummaryTemperature)}, {"messages", Array{Object{{"role", "user"}, {"content", compaction_request(messages)}}}}},
               [&](const Delta& d) {
                   if (const Words* const w = std::get_if<Words>(&d)) summary += w->text;
               },
               cancel);
    } catch (const ServerError& e) {
        return note(*chat, std::string("compaction failed: ") + e.what()), nullptr;
    }
    if (cancel.wanted() || summary.empty()) return note(*chat, "compaction cancelled"), nullptr;

    auto made = std::make_shared<Chat>();
    made->set_model(chat->model());
    made->add(Message::of(Role::system, "Compacted summary of the earlier conversation (" + why + "):\n" + std::string(trimmed(summary))));
    note(*made, "context compacted — earlier messages replaced by a summary");
    files_.save(*made);
    const std::lock_guard lock(mutex_);
    if (chat_ == chat) chat_ = made;  // else somebody opened another one meanwhile
    return made;
}

Assistant::ChatPtr Assistant::turn(ChatPtr chat) {
    const Settings s = around_.settings();
    const Probe server = ask_server();
    if (!server.online) {
        note(*chat, "LLM server unreachable at " + s.endpoint + " (" + server.error + ") — start the LLM server (vLLM/SGLang) and retry");
        return chat;
    }
    if (const std::string before = chat->model(); before != server.model) {
        if (!before.empty()) note(*chat, "model changed: " + before + " -> " + server.model + " (context budget adjusted)");
        chat->set_model(server.model);
    }
    const long long context = limit_of(s, server.model);

    if (s.compacts && chat->prompt_tokens() > context * 3 / 4) {
        // The message that is to be answered comes after the summary again, as it was.
        const auto messages = chat->messages();
        const MessagePtr asked = !messages.empty() && messages.back()->role == Role::user ? messages.back() : nullptr;
        if (const ChatPtr made = shortened(chat, "auto, context was " + grouped(chat->prompt_tokens()) + " tokens")) {
            if (asked) made->add(*asked);
            return turn(made);
        }
    }

    PromptFacts facts = around_.facts();
    facts.model = server.model;
    facts.extras = s.prompt_extras;
    const std::string prompt = system_prompt(facts);
    const Array tools = offered(*around_.tools);
    const int rounds = std::max(1, s.tool_rounds);
    for (int round = 0; round < rounds; ++round) {
        std::vector<Entry> entries = entries_of(prompt, chat->messages());
        if (fit(entries, context, ModelInfo::of(server.model).output_tokens)) note(*chat, "older messages were trimmed to fit the context window");
        Object body{{"model", server.model}, {"temperature", agent::exact(s.temperature)}, {"messages", wire(entries)}};
        if (!tools.empty()) {
            body.emplace_back("tools", tools);
            body.emplace_back("tool_choice", "auto");
        }

        const std::uint64_t written = chat->add(Message::of(Role::assistant));
        const auto notice = [&](std::string text) { chat->edit(written, [&](Message& m) { m.notice = std::move(text); }); };
        CallPieces pieces;
        std::string finish;
        Cancel cancel;
        try {
            stream(s, std::move(body), [&](const Delta& d) {
                if (const Words* const w = std::get_if<Words>(&d)) chat->edit(written, [&](Message& m) { m.text += w->text; });
                else if (const Reasoning* const r = std::get_if<Reasoning>(&d)) chat->edit(written, [&](Message& m) { m.reasoning += r->text; });
                else if (const CallPiece* const c = std::get_if<CallPiece>(&d)) pieces.add(*c);
                else if (const Finish* const f = std::get_if<Finish>(&d)) finish = f->reason;
                else if (const Usage* const u = std::get_if<Usage>(&d)) chat->record_usage(u->prompt, u->completion);
            }, cancel);
        } catch (const ServerError& e) {
            notice(std::string("[stream error: ") + e.what() + "]");
            return chat;
        }
        if (cancel.wanted()) {
            notice("[cancelled]");
            return chat;
        }
        if (finish != "tool_calls" || pieces.empty()) {
            if (finish == "length") notice("[output truncated by max tokens]");
            return chat;
        }

        std::size_t at = 0;
        for (const CallPiece& c : pieces.calls()) {
            chat->edit(written, [&](Message& m) { m.calls.push_back({.id = c.id, .name = c.name, .arguments = c.arguments}); });
            Message told = Message::of(Role::tool);
            told.text = call_tool(*chat, written, at++, s);
            told.call_id = c.id;
            chat->add(std::move(told));
            if (const std::lock_guard lock(mutex_); closing_) return chat;
        }
        files_.save(*chat);
    }
    note(*chat, "tool-iteration budget exhausted — asking the model to wrap up");
    return chat;
}

std::string Assistant::call_tool(Chat& chat, std::uint64_t message, std::size_t at, const Settings& s) {
    ToolCall call;
    const auto set = [&](CallStatus status, std::optional<std::string> result = {}, std::shared_ptr<const std::string> png = {}) {
        chat.edit(message, [&](Message& m) {
            ToolCall& c = m.calls[at];
            c.status = status;
            if (result) c.result = std::move(result);
            c.png = std::move(png);
            call = c;
        });
        return call.result.value_or("");
    };
    set(CallStatus::pending);
    const ToolKind kind = kind_of(call.name);
    const Consent policy = kind == ToolKind::reads ? s.reading : kind == ToolKind::changes ? s.changing : s.replacing;
    if (policy == Consent::deny) return set(CallStatus::denied, "Denied by user policy (" + std::string(name_of(kind)) + " tools are disabled)");
    if (policy == Consent::ask) {
        bool asks = false;
        {
            const std::lock_guard lock(mutex_);
            asks = !always_.contains(call.name);
        }
        if (asks) {
            set(CallStatus::awaiting_approval);
            if (!allowed(call)) return set(CallStatus::denied, "Denied by the user");
        }
    }
    set(CallStatus::running);
    ToolResult r = use(*around_.tools, call.name, call.arguments);
    return set(r.error ? CallStatus::error : CallStatus::ok, std::move(r.text), std::move(r.png));
}

bool Assistant::allowed(const ToolCall& call) {
    std::unique_lock lock(mutex_);
    question_ = Question{call.name, call.arguments};
    answer_.reset();
    changed_.wait_for(lock, kPatience, [this] { return answer_ || closing_; });
    question_.reset();
    return std::exchange(answer_, std::nullopt).value_or(false);
}

}  // namespace mason::editor::assistant
