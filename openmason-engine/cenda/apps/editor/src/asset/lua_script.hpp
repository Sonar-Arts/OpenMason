// A Lua state of the UI runtime's host (mason/lua_host.h) with one function `host(name, ...)`, for scripts of plugins.
#pragma once

#include "core/value.hpp"

#include <chrono>
#include <functional>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace mason::editor {

// A call was stopped. The state can be used further.
class LuaTooLong : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

class LuaScript {
public:
    // The arguments without the name. What it throws is an error in the script.
    using Host = std::function<Value(std::string_view name, const std::vector<Value>& arguments)>;
    // prelude: runs first and sees `__host`. longest: a call that takes longer is stopped.
    LuaScript(std::string_view prelude, Host host, std::size_t memory, std::chrono::milliseconds longest);
    ~LuaScript();
    LuaScript(const LuaScript&) = delete;
    LuaScript& operator=(const LuaScript&) = delete;

    // All throw std::runtime_error with the script's message.
    void run(const std::string& source, const std::string& name);
    int reference(const std::string& global);  // of a function, which is no global any more afterwards
    std::vector<Value> call(int function, const std::vector<Value>& arguments);

private:
    struct State;
    std::unique_ptr<State> state_;
};

}  // namespace mason::editor
