// Stops a script's call that takes too long.
#pragma once

#include "mason/lua_host.h"

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <thread>

namespace mason::editor {

class LuaWatchdog {
public:
    // Such a call ends with CL_ERR_DEADLINE. The state has to outlive this.
    LuaWatchdog(cl_state* state, std::chrono::milliseconds longest) : thread_([this, state, longest] { watch(state, longest); }) {}
    ~LuaWatchdog() {
        {
            const std::scoped_lock lock(mutex_);
            stop_ = true;
        }
        wake_.notify_all();
        thread_.join();
    }
    LuaWatchdog(const LuaWatchdog&) = delete;
    LuaWatchdog& operator=(const LuaWatchdog&) = delete;

private:
    void watch(cl_state* state, std::chrono::milliseconds longest) {
        std::uint64_t seen = 0;
        auto since = std::chrono::steady_clock::now();
        std::unique_lock lock(mutex_);
        while (!wake_.wait_for(lock, std::chrono::milliseconds(100), [this] { return stop_; })) {
            const std::uint64_t token = cl_watch_token(state);
            const auto now = std::chrono::steady_clock::now();
            if (token != seen) {
                seen = token;
                since = now;
            } else if (token && now - since > longest) {
                cl_interrupt(state, token);
            }
        }
    }

    std::mutex mutex_;
    std::condition_variable wake_;
    bool stop_ = false;
    std::thread thread_;  // the last: it uses the others
};

}  // namespace mason::editor
