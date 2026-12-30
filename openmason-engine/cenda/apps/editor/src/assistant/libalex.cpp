#include "assistant/libalex.hpp"

#include "agent/json_text.hpp"
#include "assistant/child_process.hpp"
#include "assistant/text.hpp"
#include "core/log.hpp"

#include <algorithm>
#include <stdexcept>

namespace mason::editor::assistant {

namespace {

constexpr std::size_t kErrorLines = 40, kErrorLinesTold = 5;

std::optional<std::vector<std::string>> command_in(const Value& server) {
    const std::string* const program = server["command"].string();
    if (!program || blank(*program)) return std::nullopt;
    std::vector<std::string> out{*program};
    if (const Array* const arguments = server["args"].array()) {
        for (const Value& a : *arguments) {
            if (!a.string()) return std::nullopt;
            out.push_back(*a.string());
        }
    }
    return out;
}

Value json_of(const fs::path& file) {
    const auto text = read_file(file);
    std::string error;
    const auto v = text ? parse_json(*text, &error) : std::nullopt;
    if (text && !v) log_info("Not read for libalex: {}: {}", to_utf8(file), error);
    return v.value_or(Value());
}

}  // namespace

std::optional<std::vector<std::string>> find_libalex(const fs::path& home) {
    if (auto c = command_in(json_of(home / ".pi" / "agent" / "libalex.json"))) return c;
    return command_in(json_of(home / ".claude.json")["mcpServers"]["libalex"]);
}

Libalex::Libalex(std::vector<std::string> command) : Libalex(std::move(command), Patience{}) {}
Libalex::Libalex(std::vector<std::string> command, Patience patience) : command_(std::move(command)), patience_(patience) {}

Libalex::~Libalex() {
    close();
    const std::lock_guard lock(calls_);
    end();
}

void Libalex::close() {
    const std::lock_guard lock(mutex_);
    closed_ = true;
    changed_.notify_all();
}

void Libalex::end() {
    process_.reset();
}

std::string Libalex::recall(const std::string& query, const std::string& collection, int most) {
    const std::lock_guard one(calls_);
    start();
    Object arguments{{"query", query}};
    if (!blank(collection)) arguments.emplace_back("collection", collection);
    arguments.emplace_back("k", std::clamp(most, 1, 10));
    const Value result = call("tools/call", Object{{"name", "libalex_recall"}, {"arguments", std::move(arguments)}}, patience_.call);
    std::string text;
    if (const Array* const content = result["content"].array()) {
        for (const Value& c : *content) {
            if (c["type"].as_string() == "text") text += c["text"].as_string() + "\n";
        }
    }
    text = trimmed(text);
    return text.empty() ? agent::compact_json(result) : text;
}

void Libalex::start() {
    const auto now = std::chrono::steady_clock::now();
    bool ended = false;
    {
        const std::lock_guard lock(mutex_);
        if (closed_) throw std::runtime_error("libalex closed");
        ended = ended_;
    }
    if (process_ && (ended || now - used_ > patience_.idle)) end();
    used_ = now;
    if (process_) return;
    log_info("Starting libalex: {}", command_.front());
    {
        const std::lock_guard lock(mutex_);
        ended_ = false;
        errors_.clear();
    }
    try {
        process_ = std::make_unique<ChildProcess>(
            command_,
            [this](std::string_view line) {
                auto message = parse_json(line);
                const std::lock_guard lock(mutex_);
                if (!message || (*message)["id"].as_integer(-1) != awaited_) return;
                answer_ = std::move(*message);
                changed_.notify_all();
            },
            [this](std::string_view line) {
                const std::lock_guard lock(mutex_);
                errors_.emplace_back(line);
                if (errors_.size() > kErrorLines) errors_.pop_front();
            },
            [this] {
                const std::lock_guard lock(mutex_);
                ended_ = true;
                changed_.notify_all();
            });
    } catch (const std::exception& e) {
        throw std::runtime_error(std::string("libalex is configured but failed to start: ") + e.what());
    }
    try {
        call("initialize", Object{{"protocolVersion", "2024-11-05"}, {"capabilities", Object{}}, {"clientInfo", Object{{"name", "open-mason"}, {"version", "1.0"}}}}, patience_.start);
        send(Object{{"jsonrpc", "2.0"}, {"method", "notifications/initialized"}});
    } catch (const std::exception& e) {
        const std::string why = std::string("libalex is configured but failed its MCP handshake: ") + e.what() + last_words();
        end();
        throw std::runtime_error(why);
    }
}

Value Libalex::call(const std::string& method, Value params, std::chrono::milliseconds patience) {
    const std::int64_t id = next_++;
    {
        const std::lock_guard lock(mutex_);
        awaited_ = id;
        answer_.reset();
    }
    send(Object{{"jsonrpc", "2.0"}, {"id", id}, {"method", method}, {"params", std::move(params)}});
    std::optional<Value> answer;
    {
        std::unique_lock lock(mutex_);
        changed_.wait_for(lock, patience, [this] { return answer_ || ended_ || closed_; });
        awaited_ = 0;
        answer = std::exchange(answer_, std::nullopt);
        if (!answer && (ended_ || closed_)) throw std::runtime_error("libalex closed");
    }
    if (!answer) throw std::runtime_error("libalex call timed out after " + std::to_string(std::chrono::duration_cast<std::chrono::seconds>(patience).count()) + "s" + last_words());
    if (const Value& error = (*answer)["error"]; error.object()) throw std::runtime_error("libalex error: " + error["message"].as_string(agent::compact_json(error)));
    return (*answer)["result"];
}

void Libalex::send(const Value& message) {
    if (!process_->write(agent::compact_json(message) + "\n")) throw std::runtime_error("libalex closed");
}

std::string Libalex::last_words() const {
    const std::lock_guard lock(mutex_);
    std::string out;
    for (std::size_t i = errors_.size() - std::min(errors_.size(), kErrorLinesTold); i < errors_.size(); ++i) out += (out.empty() ? " | stderr: " : " / ") + errors_[i];
    return out;
}

}  // namespace mason::editor::assistant
