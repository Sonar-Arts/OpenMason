// A server of language models, as OpenAI's API has it (vLLM, SGLang): which model it serves, and an answer as it is written.
#pragma once

#include "core/value.hpp"

#include <atomic>
#include <functional>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace mason::editor::assistant {

// What came of a request, in words for whoever sits here.
struct ServerError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// What is known of a model the server may have. Which one it serves is asked, never assumed.
struct ModelInfo {
    long long context_tokens = 32'768, output_tokens = 4'096;
    static ModelInfo of(std::string_view id);
};

// ---- An answer, piece by piece
struct Words {
    std::string text;
};
struct Reasoning {
    std::string text;
};
struct CallPiece {  // those with one index belong together
    int index = 0;
    std::string id, name, arguments;
};
struct Finish {
    std::string reason;  // "stop", "tool_calls", "length"
};
struct Usage {
    long long prompt = 0, completion = 0;
};
using Delta = std::variant<Words, Reasoning, CallPiece, Finish, Usage>;

// A line of the stream. Nothing for what is none or cannot be read: one bad line does not end an answer.
std::vector<Delta> read_event(std::string_view line);
bool ends_stream(std::string_view line);

class CallPieces {
public:
    void add(const CallPiece& piece);
    bool empty() const { return calls_.empty(); }
    std::vector<CallPiece> calls() const;  // put together; one without an id gets one

private:
    std::vector<CallPiece> calls_;
};

// Lets a request go from another thread.
class Cancel {
public:
    void now();
    bool wanted() const { return wanted_; }

private:
    friend class Server;
    std::atomic<bool> wanted_ = false;
    std::mutex mutex_;
    std::function<void()> stop_;
};

class Server {
public:
    // endpoint: "http://localhost:8001/v1"; https only where the editor was built with OpenSSL.
    Server(std::string endpoint, std::string key);

    // Both wait, and throw ServerError.
    std::vector<std::string> models() const;
    // body: the whole request but for "stream". Returns at the end of the answer, or soon after `cancel`.
    void stream(Object body, const std::function<void(const Delta&)>& take, Cancel& cancel) const;

private:
    std::string address_, path_, key_;
    std::string problem_;  // why the endpoint is none
};

}  // namespace mason::editor::assistant
