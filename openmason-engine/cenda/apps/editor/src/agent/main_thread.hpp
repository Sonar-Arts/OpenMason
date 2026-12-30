// The editor's own thread, for tools: they are called on others, and everything that is open belongs to that one.
#pragma once

#include <chrono>
#include <condition_variable>
#include <deque>
#include <exception>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <type_traits>

namespace mason::editor::agent {

class MainThread {
public:
    static constexpr std::chrono::milliseconds kPatience{30'000};

    // The thread that makes it is the one. Once a frame there: runs what waits.
    void pump();
    // From then on nothing is run, and whoever waits is told so.
    void close();
    bool here() const { return std::this_thread::get_id() == thread_; }

    // Runs it there, or at once when this is that thread, and waits for it. What it throws is thrown here. Not begun within
    // `patience` it never runs, and this throws; begun, it is waited for: it may use what is on the caller's stack.
    template <typename F>
    auto run(F&& what, std::chrono::milliseconds patience = kPatience) -> std::invoke_result_t<F&> {
        using Result = std::invoke_result_t<F&>;
        if (here()) return what();
        if constexpr (std::is_void_v<Result>) {
            wait_for([&] { what(); }, patience);
        } else {
            std::optional<Result> out;
            wait_for([&] { out.emplace(what()); }, patience);
            return *std::move(out);
        }
    }

private:
    struct Job {
        std::function<void()> what;
        enum { waiting, running, done, dropped } state = waiting;
        std::exception_ptr error;
    };
    void wait_for(std::function<void()> what, std::chrono::milliseconds patience);

    const std::thread::id thread_ = std::this_thread::get_id();
    std::mutex mutex_;
    std::condition_variable changed_;
    std::deque<std::shared_ptr<Job>> jobs_;
    bool closed_ = false;
};

}  // namespace mason::editor::agent
