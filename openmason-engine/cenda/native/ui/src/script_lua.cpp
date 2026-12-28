#include "script_lua.hpp"

#include "script.hpp"
#include "text_edit.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <span>
#include <stdexcept>
#include <thread>
#include <utility>

extern "C" {
#include "lauxlib.h"
#include "lua.h"
}

namespace mason::ui {

namespace {

int64_t now_ns() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// One thread for every open state, there only while a state is.
class Watchdog {
public:
    void watch(LuaState& s) {
        const std::lock_guard lifecycle(lifecycle_);
        {
            const std::lock_guard lock(mutex_);
            states_.push_back(&s);
            stop_ = false;
        }
        if (!thread_.joinable()) thread_ = std::thread([this] { run(); });
    }

    // Afterwards it never touches `s` again.
    void unwatch(LuaState& s) {
        const std::lock_guard lifecycle(lifecycle_);
        {
            const std::lock_guard lock(mutex_);
            std::erase(states_, &s);
            stop_ = states_.empty();
            if (!stop_) return;
        }
        wake_.notify_one();
        thread_.join();
    }

private:
    void run() {
        std::unique_lock lock(mutex_);
        while (!stop_) {
            const int64_t now = now_ns();
            for (LuaState* s : states_) s->check_deadline(now);
            wake_.wait_for(lock, std::chrono::milliseconds(1), [this] { return stop_; });
        }
    }

    std::mutex lifecycle_, mutex_;
    std::condition_variable wake_;
    std::vector<LuaState*> states_;
    std::thread thread_;
    bool stop_ = false;
};

// Never destroyed: a screen left open at exit must not terminate the process over a running thread.
Watchdog& watchdog() {
    static Watchdog& instance = *new Watchdog;
    return instance;
}

// Lua strings are bytes; the rest of the runtime holds text.
std::string as_text(const std::string& s) {
    return std::ranges::all_of(s, [](char c) { return static_cast<unsigned char>(c) < 0x80; }) ? s : utf8(utf16(s));
}

}  // namespace

// --- Values ---------------------------------------------------------------------------------------------------

Value from_lua(const Value& v) {
    if (const double* n = v.number(); n != nullptr && !std::isfinite(*n)) throw std::invalid_argument("number must be finite, got " + java_text(*n));
    if (const std::string* s = v.string()) return as_text(*s);
    if (const Array* a = v.array()) {
        Array out;
        out.reserve(a->size());
        for (const Value& item : *a) out.push_back(from_lua(item));
        return out;
    }
    if (const Object* o = v.object()) {
        Object out;
        out.reserve(o->size());
        for (const Field& f : *o) out.emplace_back(as_text(f.first), from_lua(f.second));
        return out;
    }
    return v;
}

void LuaValues::add(const Value& value) {
    if (const double* n = value.number(); n != nullptr && !std::isfinite(*n)) {
        throw std::invalid_argument("Lua values from the host must be finite, got " + java_text(*n));
    }
    encode(value, bytes);
    count++;
}

void LuaValues::add_ref(int registry_ref) {
    const auto ref = static_cast<int32_t>(registry_ref);
    bytes.push_back(CL_TAG_REF);
    bytes.resize(bytes.size() + sizeof ref);
    std::memcpy(bytes.data() + bytes.size() - sizeof ref, &ref, sizeof ref);
    count++;
}

// --- The state --------------------------------------------------------------------------------------------------

LuaState::LuaState(std::size_t memory_limit, std::optional<uint32_t> seed, int64_t instruction_budget, double deadline_ms, HostFunction host)
    : state_(seed ? cl_state_new_seeded(memory_limit, *seed) : cl_state_new(memory_limit)), host_(std::move(host)),
      deadline_ns_(static_cast<int64_t>(deadline_ms * 1e6)) {
    if (state_ == nullptr) throw std::runtime_error("no Lua state fits " + std::to_string(memory_limit) + " bytes");
    cl_set_budget(state_, instruction_budget);
    watchdog().watch(*this);
}

LuaState::~LuaState() {
    watchdog().unwatch(*this);
    cl_state_close(state_);
}

void LuaState::register_host(int environment, const char* name, int context) {
    bridges_.push_back(std::make_unique<Bridge>(Bridge{*this, context}));
    cl_register_host_v(state_, environment, name, host_call, static_cast<int64_t>(reinterpret_cast<intptr_t>(bridges_.back().get())));
}

int LuaState::bind_buffer(int environment, const std::string& name, std::vector<float>& data) {
    const int id = cl_bind_buffer(state_, environment, name.c_str(), data.data(), static_cast<int32_t>(data.size()));
    if (id < 0) throw std::runtime_error("cl_bind_buffer failed (" + std::to_string(-id) + "): " + last_error());
    return id;
}

int LuaState::call(int function, const LuaValues& arguments, std::array<Value, 4>* results) {
    const bool from_host = host_since_.load(std::memory_order_relaxed) != 0;  // a host function calls back into a script
    if (from_host) stop_host_clock();
    const uint8_t* out = nullptr;
    int32_t length = 0, count = 0;
    const int status = cl_call_v(state_, function, arguments.bytes.data(), static_cast<int32_t>(arguments.bytes.size()), arguments.count,
                                 results == nullptr ? 0 : static_cast<int32_t>(results->size()), &out, &length, &count);
    if (from_host) start_host_clock();
    if (status == CL_OK && results != nullptr) {
        const std::span bytes(out, static_cast<std::size_t>(length));
        std::size_t at = 0;
        for (int i = 0; i < count; i++) (*results)[static_cast<std::size_t>(i)] = decode(bytes, at);
    }
    return status;
}

std::string LuaState::last_error() const { return as_text(cl_last_error(state_)); }

// --- Host functions -----------------------------------------------------------------------------------------------

int32_t LuaState::host_call(int64_t bridge, const uint8_t* arguments, int32_t length, int32_t count) {
    const Bridge& b = *reinterpret_cast<const Bridge*>(static_cast<intptr_t>(bridge));
    return b.lua.run_host(b.context, arguments, length, count);
}

// Nothing may throw through the VM.
int32_t LuaState::run_host(int context, const uint8_t* arguments, int32_t length, int32_t count) {
    const bool too_deep = host_depth_ >= kMaxHostDepth;
    LuaValues& out = host_results_[static_cast<std::size_t>(std::min(host_depth_, kMaxHostDepth - 1))];
    int32_t written = -1;
    std::string problem = "host calls nested deeper than " + std::to_string(kMaxHostDepth);
    if (!too_deep) {
        host_depth_++;
        start_host_clock();
        try {
            out = LuaValues();
            const std::span bytes(arguments, static_cast<std::size_t>(length));
            std::vector<Value> values;
            values.reserve(static_cast<std::size_t>(count));
            std::size_t at = 0;
            for (int32_t i = 0; i < count; i++) values.push_back(decode(bytes, at));
            host_(context, std::move(values), out);
            written = out.count;
        } catch (const std::exception& e) {
            problem = e.what();
        }
        stop_host_clock();
        host_depth_--;
    }
    if (written < 0) out.bytes.assign(problem.c_str(), problem.c_str() + problem.size() + 1);
    cl_set_host_buffer(state_, out.bytes.data(), static_cast<int32_t>(out.bytes.size()));
    return written;
}

// --- The deadline --------------------------------------------------------------------------------------------------

void LuaState::start_host_clock() { host_since_ = now_ns(); }

// The total grows before the segment ends: a sample in between counts it twice and so spares the call, never the reverse.
void LuaState::stop_host_clock() {
    host_total_ += now_ns() - host_since_;
    host_since_ = 0;
}

void LuaState::check_deadline(int64_t now) {
    const uint64_t call = cl_watch_token(state_);
    const int64_t since = host_since_;  // before the total, see stop_host_clock
    const int64_t host = host_total_ + (since == 0 ? 0 : std::max<int64_t>(0, now - since));
    if (call != seen_call_) {
        seen_call_ = call;
        seen_at_ = now;
        seen_host_ = host;
    } else if (call != 0 && (now - seen_at_) - (host - seen_host_) > deadline_ns_) {
        cl_interrupt(state_, call);
    }
}

std::string script_error(std::string_view source, const std::string& chunk) {
    const std::unique_ptr<lua_State, decltype(&lua_close)> lua(luaL_newstate(), lua_close);
    if (lua == nullptr) throw std::bad_alloc();
    if (luaL_loadbufferx(lua.get(), source.data(), source.size(), ("=" + chunk).c_str(), "t") == LUA_OK) return {};
    return lua_tostring(lua.get(), -1);
}

}  // namespace mason::ui
