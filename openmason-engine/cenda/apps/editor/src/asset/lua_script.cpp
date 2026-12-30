#include "asset/lua_script.hpp"

#include "mason/lua_host.h"
#include "plugin/lua_watchdog.hpp"

#include <algorithm>
#include <optional>
#include <random>
#include <span>
#include <stdexcept>

namespace mason::editor {

struct LuaScript::State {
    State(Host h, std::size_t memory)
        : host(std::move(h)), owned(cl_state_new_seeded(memory, std::random_device{}()), cl_state_close), lua(owned.get()), buffer(4096) {
        if (!lua) throw std::runtime_error("no memory for a script");
        cl_set_host_buffer(lua, buffer.data(), static_cast<int32_t>(buffer.size()));
        // The callback gets an integer back: this object.
        check(cl_register_host_v(lua, 0, "__host", &State::upcall, static_cast<int64_t>(reinterpret_cast<intptr_t>(this))));
    }

    void check(int32_t status) const {
        if (status == CL_ERR_DEADLINE) throw LuaTooLong("it took too long and was stopped");
        if (status != CL_OK) throw std::runtime_error(cl_last_error(lua));
    }
    void run(std::string_view source, const char* name) const { check(cl_run(lua, source.data(), source.size(), name, 0)); }

    static int32_t upcall(int64_t self, const std::uint8_t* arguments, int32_t length, int32_t count) {
        return reinterpret_cast<State*>(static_cast<intptr_t>(self))->serve({arguments, static_cast<std::size_t>(length)}, count);
    }

    // The result, or an error message, goes into the buffer. No exception may reach Lua.
    int32_t serve(std::span<const std::uint8_t> bytes, int32_t count) {
        std::vector<std::uint8_t> out;
        int32_t results = 1;
        try {
            std::size_t at = 0;
            const Value name = count > 0 ? decode(bytes, at) : Value();
            std::vector<Value> arguments;
            for (int32_t i = 1; i < count; ++i) arguments.push_back(decode(bytes, at));
            if (!name.string()) throw std::invalid_argument("a call of the host needs a name");
            const Value result = host(*name.string(), arguments);
            if (result.is_null()) results = 0;
            else encode(result, out);
        } catch (const std::exception& e) {
            const std::string_view why = e.what();
            out.assign(why.begin(), why.end());
            out.push_back(0);
            results = -1;
        }
        if (out.size() > buffer.size()) {
            buffer.resize(out.size() * 2);
            cl_set_host_buffer(lua, buffer.data(), static_cast<int32_t>(buffer.size()));
        }
        std::ranges::copy(out, buffer.begin());
        return results;
    }

    Host host;
    std::unique_ptr<cl_state, void (*)(cl_state*)> owned;
    cl_state* lua;
    std::vector<std::uint8_t> buffer;
    std::optional<LuaWatchdog> watchdog;  // the last: it looks at the state until it is gone
};

LuaScript::LuaScript(std::string_view prelude, Host host, std::size_t memory, std::chrono::milliseconds longest)
    : state_(std::make_unique<State>(std::move(host), memory)) {
    state_->run(prelude, "=mason");
    state_->watchdog.emplace(state_->lua, longest);
}

LuaScript::~LuaScript() = default;

void LuaScript::run(const std::string& source, const std::string& name) { state_->run(source, ("@" + name).c_str()); }

int LuaScript::reference(const std::string& global) {
    const int32_t function = cl_ref_function(state_->lua, 0, global.c_str());
    if (function <= 0) throw std::runtime_error("there is no function " + global);
    state_->run(global + " = nil", "=mason");
    return function;
}

std::vector<Value> LuaScript::call(int function, const std::vector<Value>& arguments) {
    constexpr int32_t kMostResults = 8;
    std::vector<std::uint8_t> bytes;
    for (const Value& a : arguments) encode(a, bytes);
    const std::uint8_t* out = nullptr;
    int32_t length = 0, count = 0;
    state_->check(cl_call_v(state_->lua, function, bytes.data(), static_cast<int32_t>(bytes.size()), static_cast<int32_t>(arguments.size()), kMostResults,
                            &out, &length, &count));
    std::vector<Value> results;
    std::size_t at = 0;
    for (int32_t i = 0; i < count; ++i) results.push_back(decode({out, static_cast<std::size_t>(length)}, at));
    return results;
}

}  // namespace mason::editor
