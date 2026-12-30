#include "assistant/chat.hpp"

#include "core/log.hpp"
#include "core/value.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <ctime>
#include <stdexcept>

namespace mason::editor::assistant {

namespace {

constexpr std::array<std::string_view, 4> kRoles{"SYSTEM", "USER", "ASSISTANT", "TOOL"};
constexpr std::array<std::string_view, 6> kStatus{"PENDING", "AWAITING_APPROVAL", "RUNNING", "OK", "ERROR", "DENIED"};
constexpr std::size_t kListed = 30;

template <typename E, std::size_t N>
E named(const std::array<std::string_view, N>& names, const std::string& name) {
    const auto at = std::ranges::find(names, std::string_view(name));
    if (at == names.end()) throw std::runtime_error("'" + name + "' is nothing a chat has");
    return static_cast<E>(at - names.begin());
}

std::optional<std::string> text_in(const Value& v) { return v.string() ? std::optional(*v.string()) : std::nullopt; }

std::string stamp() {
    const std::time_t now = std::time(nullptr);
    std::tm t{};
#ifdef _WIN32
    localtime_s(&t, &now);
#else
    localtime_r(&now, &t);
#endif
    std::array<char, 32> out{};
    return {out.data(), std::strftime(out.data(), out.size(), "%Y%m%d-%H%M%S", &t)};
}

}  // namespace

std::string_view name_of(Role r) { return kRoles[static_cast<std::size_t>(r)]; }
std::string_view name_of(CallStatus s) { return kStatus[static_cast<std::size_t>(s)]; }

Message Message::of(Role role, std::string text) {
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    return {.role = role, .at = std::chrono::duration_cast<std::chrono::milliseconds>(now).count(), .text = std::move(text)};
}

std::uint64_t Chat::add(Message m) {
    static std::atomic<std::uint64_t> next = 1;
    const std::uint64_t id = m.id = next++;
    const std::lock_guard lock(mutex_);
    messages_.push_back(std::make_shared<const Message>(std::move(m)));
    ++revision_;
    return id;
}

std::vector<MessagePtr> Chat::messages() const {
    const std::lock_guard lock(mutex_);
    return messages_;
}

std::uint64_t Chat::revision() const {
    const std::lock_guard lock(mutex_);
    return revision_;
}

std::string Chat::model() const {
    const std::lock_guard lock(mutex_);
    return model_;
}

void Chat::set_model(std::string id) {
    const std::lock_guard lock(mutex_);
    model_ = std::move(id);
    ++revision_;
}

void Chat::record_usage(long long prompt, long long) {
    const std::lock_guard lock(mutex_);
    prompt_tokens_ = prompt;
    ++revision_;
}

long long Chat::prompt_tokens() const {
    const std::lock_guard lock(mutex_);
    return prompt_tokens_;
}

void ChatFiles::save(Chat& chat) {
    const std::lock_guard lock(mutex_);
    const auto messages = chat.messages();
    if (messages.empty()) return;
    std::error_code e;
    fs::create_directories(folder_, e);
    {
        const std::lock_guard held(chat.mutex_);
        const std::string base = stamp();
        for (int n = 1; chat.file_.empty(); ++n) {
            const std::string name = base + (n == 1 ? "" : "-" + std::to_string(n)) + ".json";
            if (!fs::exists(folder_ / name, e)) chat.file_ = name;
        }
    }
    Array rows;
    for (const MessagePtr& m : messages) {
        Object row{{"role", name_of(m->role)}, {"at", m->at}, {"text", m->text}};
        if (!m->reasoning.empty()) row.emplace_back("reasoning", m->reasoning);
        if (m->call_id) row.emplace_back("toolCallId", *m->call_id);
        if (m->notice) row.emplace_back("notice", *m->notice);
        if (!m->calls.empty()) {
            Array calls;
            for (const ToolCall& c : m->calls) {
                Object call{{"id", c.id}, {"name", c.name}, {"args", c.arguments}, {"status", name_of(c.status)}};
                if (c.result) call.emplace_back("result", *c.result);
                calls.push_back(std::move(call));
            }
            row.emplace_back("toolCalls", std::move(calls));
        }
        rows.push_back(std::move(row));
    }
    const std::string model = chat.model();
    std::string error;
    if (!write_file(folder_ / chat.file_, write_json(Object{{"model", model.empty() ? Value() : Value(model)}, {"messages", std::move(rows)}}), &error)) {
        log_warning("The chat was not saved: {}", error);
    }
}

std::vector<std::string> ChatFiles::list() const {
    std::vector<std::string> out;
    std::error_code e;
    for (fs::directory_iterator at(folder_, e), end; !e && at != end; at.increment(e)) {
        if (at->path().extension() == ".json") out.push_back(to_utf8(at->path().filename()));
    }
    std::ranges::sort(out, std::greater{});
    if (out.size() > kListed) out.resize(kListed);
    return out;
}

std::shared_ptr<Chat> ChatFiles::load(const std::string& name) const {
    const auto text = read_file(folder_ / from_utf8(name));
    if (!text) throw std::runtime_error(to_utf8(folder_ / from_utf8(name)));
    std::string error;
    const auto root = parse_json(*text, &error);
    if (!root) throw std::runtime_error(error);
    auto chat = std::make_shared<Chat>();
    chat->model_ = (*root)["model"].as_string();
    if (const Array* const rows = (*root)["messages"].array()) {
        for (const Value& row : *rows) {
            Message m{.role = named<Role>(kRoles, row["role"].as_string("USER")), .at = row["at"].as_integer(0), .text = row["text"].as_string(),
                      .reasoning = row["reasoning"].as_string(), .notice = text_in(row["notice"]), .call_id = text_in(row["toolCallId"])};
            if (const Array* const calls = row["toolCalls"].array()) {
                for (const Value& c : *calls) {
                    m.calls.push_back({.id = c["id"].as_string(), .name = c["name"].as_string(), .arguments = c["args"].as_string(),
                                       .status = named<CallStatus>(kStatus, c["status"].as_string("OK")), .result = text_in(c["result"])});
                }
            }
            chat->add(std::move(m));
        }
    }
    chat->file_ = name;
    return chat;
}

}  // namespace mason::editor::assistant
