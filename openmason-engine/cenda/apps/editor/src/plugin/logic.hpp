// A plugin's code. The contract is language-neutral: host functions by name with one object of arguments and one result,
// events by name with one object, all in Value. Lua is the first language (lua_logic.cpp); C# is to be the second.
#pragma once

#include "core/value.hpp"

#include <algorithm>
#include <functional>
#include <memory>
#include <string>

namespace mason::editor {

// What a plugin calls. Throws std::exception for a call that cannot be served; the plugin sees its message as an error.
using HostCall = std::function<Value(std::string_view function, const Value& arguments)>;

class PluginLogic {
public:
    virtual ~PluginLogic() = default;
    // Runs the plugin's file, which names its handlers. Every function here throws std::runtime_error when the plugin's code
    // fails or takes too long.
    virtual void start() = 0;
    virtual bool handles_command(std::string_view id) const = 0;
    virtual void command(std::string_view id) = 0;
    virtual void event(std::string_view name, const Value& payload) = 0;
    virtual bool handles_tool(std::string_view name) const = 0;
    virtual Value tool(std::string_view name, const Value& arguments) = 0;
};

// `file` names the script in messages.
std::unique_ptr<PluginLogic> make_lua_logic(std::string source, std::string file, HostCall host);

// What a script's error says, without the calls that led there.
inline std::string without_trace(std::string error) {
    error.resize(std::min(error.size(), error.find("\nstack traceback:")));
    return error;
}

}  // namespace mason::editor
