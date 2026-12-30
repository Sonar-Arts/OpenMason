#include "assistant/llm.hpp"

#include "agent/json_text.hpp"
#include "assistant/text.hpp"
#include "core/files.hpp"

#include <httplib.h>

#include <algorithm>
#include <chrono>

namespace mason::editor::assistant {

namespace {

using namespace std::chrono_literals;

constexpr auto kConnect = 5s, kProbe = 3s;
constexpr auto kAnswer = 30min;  // a model may think for long before the first word
constexpr std::size_t kErrorBytes = 4096, kErrorShown = 300;
constexpr int kMostCalls = 256;  // of one answer

struct Known {
    std::string_view id;
    ModelInfo info;
};
constexpr Known kKnown[] = {{"deepseek-v4-flash", {1'048'576, 65'536}},
                            {"qwen3.8-27b", {262'144, 32'768}},
                            {"qwen3.8-flash-next", {262'144, 32'768}},
                            {"laguna", {262'144, 32'768}}};

// What a server says is wrong, out of the JSON it may be wrapped in.
std::string reason_in(const std::string& body) {
    const Value v = parse_json(body).value_or(Value());
    if (const std::string* const s = v["error"]["message"].string()) return *s;
    if (const std::string* const s = v["message"].string()) return *s;
    return utf16_length(body) > kErrorShown ? std::string(first_units(body, kErrorShown)) + "…" : body;
}

httplib::Client client_for(const std::string& address, std::chrono::milliseconds patience) {
    httplib::Client c(address);
    c.set_connection_timeout(kConnect);
    c.set_read_timeout(patience);
    c.set_write_timeout(patience);
    c.set_keep_alive(false);
    return c;
}

httplib::Headers headers(const std::string& key) { return {{"Authorization", "Bearer " + key}}; }

}  // namespace

ModelInfo ModelInfo::of(std::string_view id) {
    const std::string wanted = lower(id);
    const auto at = std::ranges::find(kKnown, wanted, &Known::id);
    return at == std::end(kKnown) ? ModelInfo{} : at->info;
}

bool ends_stream(std::string_view line) { return trimmed(line) == "data: [DONE]"; }

std::vector<Delta> read_event(std::string_view line) {
    std::vector<Delta> out;
    if (!line.starts_with("data:") || ends_stream(line)) return out;
    const auto root = parse_json(trimmed(line.substr(5)));
    if (!root) return out;
    if (const Value& usage = (*root)["usage"]; usage.find("prompt_tokens")) out.push_back(Usage{usage["prompt_tokens"].as_integer(0), usage["completion_tokens"].as_integer(0)});
    const Array* const choices = (*root)["choices"].array();
    if (!choices || choices->empty()) return out;
    const Value& choice = choices->front();
    const Value& delta = choice["delta"];
    if (std::string s = delta["content"].as_string(); !s.empty()) out.push_back(Words{std::move(s)});
    if (std::string s = delta["reasoning_content"].as_string(); !s.empty()) out.push_back(Reasoning{std::move(s)});
    if (const Array* const calls = delta["tool_calls"].array()) {
        for (const Value& c : *calls) {
            const Value& f = c["function"];
            out.push_back(CallPiece{static_cast<int>(std::clamp<std::int64_t>(c["index"].as_integer(0), 0, kMostCalls - 1)), c["id"].as_string(), f["name"].as_string(), f["arguments"].as_string()});
        }
    }
    if (const std::string* const s = choice["finish_reason"].string()) out.push_back(Finish{*s});
    return out;
}

void CallPieces::add(const CallPiece& piece) {
    const auto at = static_cast<std::size_t>(piece.index);
    while (calls_.size() <= at) calls_.push_back({static_cast<int>(calls_.size()), {}, {}, {}});
    calls_[at].id += piece.id;
    calls_[at].name += piece.name;
    calls_[at].arguments += piece.arguments;
}

std::vector<CallPiece> CallPieces::calls() const {
    auto out = calls_;
    for (CallPiece& c : out) {
        if (c.id.empty()) c.id = "call_" + std::to_string(c.index);
    }
    return out;
}

void Cancel::now() {
    wanted_ = true;
    const std::lock_guard lock(mutex_);
    if (stop_) stop_();
}

Server::Server(std::string endpoint, std::string key) : key_(std::move(key)) {
    std::string_view e = trimmed(endpoint);
    if (e.ends_with('/')) e.remove_suffix(1);
    const std::string scheme = lower(e.substr(0, std::min(e.find("://"), e.size())));
    if (scheme != "http" && scheme != "https") {
        problem_ = "'" + std::string(e) + "' is no address: it begins with http://";
        return;
    }
#ifndef CPPHTTPLIB_SSL_ENABLED
    if (scheme == "https") problem_ = "this Open Mason was built without https; use an http:// endpoint";
#endif
    const std::size_t host = scheme.size() + 3, slash = std::min(e.find('/', host), e.size());
    address_ = scheme + "://" + std::string(e.substr(host, slash - host));
    path_ = e.substr(slash);
    if (slash == host) problem_ = "'" + std::string(e) + "' names no server";
}

std::vector<std::string> Server::models() const {
    if (!problem_.empty()) throw ServerError(problem_);
    auto client = client_for(address_, kProbe);
    client.set_max_timeout(kConnect + kProbe);
    if (!client.is_valid()) throw ServerError("no server is called " + address_);
    const auto answer = client.Get(path_ + "/models", headers(key_));
    if (!answer) throw ServerError(httplib::to_string(answer.error()));
    if (answer->status != 200) throw ServerError("GET /models -> HTTP " + std::to_string(answer->status));
    std::string error;
    const auto read = parse_json(answer->body, &error);
    if (!read) throw ServerError("GET /models -> no JSON: " + error);
    std::vector<std::string> out;
    if (const Array* const data = (*read)["data"].array()) {
        for (const Value& m : *data) {
            if (const std::string* const id = m["id"].string()) out.push_back(*id);
        }
    }
    return out;
}

void Server::stream(Object body, const std::function<void(const Delta&)>& take, Cancel& cancel) const {
    if (!problem_.empty()) throw ServerError(problem_);
    body.emplace_back("stream", true);
    body.emplace_back("stream_options", Object{{"include_usage", true}});
    auto client = client_for(address_, kAnswer);
    if (!client.is_valid()) throw ServerError("no server is called " + address_);

    int status = 0;
    bool done = false;
    std::string waiting;  // the line that is not whole yet, or what the server says is wrong
    httplib::Request request;
    request.method = "POST";
    request.path = path_ + "/chat/completions";
    request.headers = headers(key_);
    request.set_header("Content-Type", "application/json");
    request.body = agent::compact_json(std::move(body));
    request.response_handler = [&](const httplib::Response& r) {
        status = r.status;
        return !cancel.wanted();
    };
    request.content_receiver = [&](const char* data, std::size_t size, std::size_t, std::size_t) {
        if (cancel.wanted()) return false;
        waiting.append(data, size);
        if (status != 200) return waiting.size() < kErrorBytes;
        std::size_t from = 0;
        for (std::size_t end; (end = waiting.find('\n', from)) != std::string::npos; from = end + 1) {
            std::string_view line = std::string_view(waiting).substr(from, end - from);
            if (line.ends_with('\r')) line.remove_suffix(1);
            if (ends_stream(line)) {
                done = true;
                return false;  // nothing comes after it
            }
            for (const Delta& d : read_event(line)) take(d);
        }
        waiting.erase(0, from);
        return true;
    };
    {
        const std::lock_guard lock(cancel.mutex_);
        cancel.stop_ = [&client] { client.stop(); };
    }
    const auto let_go = [&cancel] {
        const std::lock_guard lock(cancel.mutex_);
        cancel.stop_ = {};
    };
    httplib::Result answer;
    try {
        if (!cancel.wanted()) answer = client.send(request);
    } catch (...) {
        let_go();
        throw;
    }
    let_go();
    if (cancel.wanted() || done) return;
    if (status != 0 && status != 200) throw ServerError("HTTP " + std::to_string(status) + ": " + reason_in(waiting.substr(0, kErrorBytes)));
    if (!answer) throw ServerError(httplib::to_string(answer.error()));
    // The last line may have no end.
    if (!ends_stream(waiting)) {
        for (const Delta& d : read_event(waiting)) take(d);
    }
}

}  // namespace mason::editor::assistant
