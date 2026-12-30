// Scripts in Lua: the `om` module (om.lua) over the commands. An interim language, so there is no more to it than that: calls by name with one object of
// arguments, which another language can make as well.
#pragma once

#include "script/commands.hpp"

#include <chrono>

namespace mason::editor::script {

// It ended with an error of its own, or a command it did not catch.
struct ScriptError : std::runtime_error {
    ScriptError(const std::string& message, std::string what_to_do, Whole at) : std::runtime_error(message), hint(std::move(what_to_do)), line(at) {}
    std::string hint;
    Whole line;
};

// What it printed, at most four kilobytes of it. Throws ScriptError.
std::string run_lua(Commands& on, const std::string& source, std::chrono::milliseconds longest);

// It says nothing of om but om.ui, so it needs no model. In doubt it does.
bool only_edits_ui(std::string_view source);

}  // namespace mason::editor::script
