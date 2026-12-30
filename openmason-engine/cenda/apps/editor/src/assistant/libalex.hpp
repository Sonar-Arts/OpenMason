// libalex, a library of notes on this machine that some have (an MCP server over standard input and output): what knowledge_search looks in.
#pragma once

#include "core/files.hpp"
#include "core/value.hpp"

#include <chrono>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace mason::editor::assistant {

// How it is started, as other programs here know it: ~/.pi/agent/libalex.json, else "libalex" among the servers of ~/.claude.json. Nothing: it is not here.
std::optional<std::vector<std::string>> find_libalex(const fs::path& home);

class ChildProcess;

// Started with the first search, ended after ten minutes without one.
class Libalex {
public:
    struct Patience {
        std::chrono::milliseconds start{30'000}, call{120'000}, idle{10 * 60'000};
    };
    explicit Libalex(std::vector<std::string> command);
    Libalex(std::vector<std::string> command, Patience patience);
    ~Libalex();

    // The passages, as text. collection "": all. Waits; throws std::runtime_error. Any thread may call it.
    std::string recall(const std::string& query, const std::string& collection, int most);
    void close();  // and whoever waits is told

private:
    void start();
    Value call(const std::string& method, Value params, std::chrono::milliseconds patience);
    void send(const Value& message);
    void end();
    std::string last_words() const;  // of its errors

    const std::vector<std::string> command_;
    const Patience patience_;
    std::mutex calls_;  // one at a time
    std::unique_ptr<ChildProcess> process_;
    std::chrono::steady_clock::time_point used_;
    std::int64_t next_ = 1;

    mutable std::mutex mutex_;  // of what its threads bring
    std::condition_variable changed_;
    std::int64_t awaited_ = 0;
    std::optional<Value> answer_;
    bool ended_ = false, closed_ = false;
    std::deque<std::string> errors_;
};

}  // namespace mason::editor::assistant
