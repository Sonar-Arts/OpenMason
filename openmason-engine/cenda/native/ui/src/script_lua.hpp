// One sandboxed Lua state (mason/lua_host.h) as the script runtime uses it: values in and out, one host function per
// script environment, and a deadline that counts the time spent in Lua only.
#pragma once

#include "value.hpp"

#include "mason/lua_host.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace mason::ui {

// Encoded values of one call, in either direction. A whole number arrives in Lua as an integer: "3", not "3.0".
struct LuaValues {
    std::vector<uint8_t> bytes;
    int count = 0;

    template <typename... T>
    explicit LuaValues(const T&... values) { (add(values), ...); }

    void add(const Value& value);  // throws std::invalid_argument for a number that is not finite
    void add_ref(int registry_ref);
};
// `sent` by a script as the runtime holds values: strings are text (Lua's are bytes) and numbers finite; throws
// std::invalid_argument for one that is not.
Value from_lua(const Value& sent);

class LuaState {
public:
    // `context` is what the environment's host function was registered with; the arguments are as sent. What it throws
    // becomes a Lua error.
    using HostFunction = std::function<void(int context, std::vector<Value> arguments, LuaValues& results)>;

    // Throws std::runtime_error when the libraries do not fit the limit.
    LuaState(std::size_t memory_limit, std::optional<uint32_t> seed, int64_t instruction_budget, double deadline_ms, HostFunction host);
    ~LuaState();
    LuaState(const LuaState&) = delete;
    LuaState& operator=(const LuaState&) = delete;

    // Of the shared globals: runs a chunk (a CL_* status), and a reference to a function, 0 or less when there is none.
    int run(std::string_view source, const char* chunk) { return cl_run(state_, source.data(), source.size(), chunk, 0); }
    int function(const char* name) { return cl_ref_function(state_, 0, name); }
    int new_environment() { return cl_env_new(state_); }  // 0 or less: failed
    void release(int ref) { cl_unref(state_, ref); }
    void register_host(int environment, const char* name, int context);
    // Throws std::runtime_error. `data` stays the caller's and must outlive every script that can reach it.
    int bind_buffer(int environment, const std::string& name, std::vector<float>& data);
    int cursor(int buffer) const { return cl_buffer_cursor(state_, buffer); }

    // A CL_* status; the results, as sent, only with CL_OK and at most four of them.
    int call(int function, const LuaValues& arguments, std::array<Value, 4>* results = nullptr);
    std::string last_error() const;

    std::size_t memory_used() const { return cl_mem_used(state_); }
    std::size_t memory_peak() const { return cl_mem_peak(state_); }
    void collect_garbage() { cl_gc_collect(state_); }

    // The watchdog's side, from its thread: interrupts the running call once Lua alone took longer than the deadline.
    void check_deadline(int64_t now);

private:
    static constexpr int kMaxHostDepth = 32;

    struct Bridge {  // what the C callback gets
        LuaState& lua;
        int context;
    };

    static int32_t host_call(int64_t bridge, const uint8_t* arguments, int32_t length, int32_t count);
    int32_t run_host(int context, const uint8_t* arguments, int32_t length, int32_t count);
    void start_host_clock();
    void stop_host_clock();

    cl_state* state_;
    const HostFunction host_;
    std::vector<std::unique_ptr<Bridge>> bridges_;
    std::array<LuaValues, kMaxHostDepth> host_results_;  // read by the VM after the callback returned
    int host_depth_ = 0;

    // Time spent in host functions, which the deadline does not count: a slow action must not disable its script.
    const int64_t deadline_ns_;
    std::atomic<int64_t> host_since_{0}, host_total_{0};  // since: when the running one began, 0 while Lua runs
    uint64_t seen_call_ = 0;  // the watchdog's, with the times when it first saw that call
    int64_t seen_at_ = 0, seen_host_ = 0;
};

}  // namespace mason::ui
