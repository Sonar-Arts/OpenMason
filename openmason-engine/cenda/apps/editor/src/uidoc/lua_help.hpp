// Help with writing the code-behind of a document, from the table of the `ui` API the checker reads too (script_check.hpp): what a word can be
// completed to, and the files that teach LuaLS the API, for other editors.
#pragma once

#include "core/files.hpp"
#include "script_check.hpp"

#include <vector>

namespace mason::editor::uidoc {

namespace author = mason::ui::author;

struct Completion {
    std::vector<const author::ApiMember*> members;  // empty: nothing to offer
    std::size_t prefix = 0;                         // bytes of the word before the caret, which one of them replaces
};
// `line`: what stands before the caret in its line. After "ui." the functions, after "x:" the methods, after "function M." the hooks.
Completion complete_lua(std::string_view line);
std::string signature(const author::ApiMember& m);  // "show(target Element, on boolean) -> nil"

inline constexpr std::string_view kLuaStubs = "types/ui.d.lua", kLuaConfig = ".luarc.json";
std::string lua_stubs();
std::string lua_config();
void write_lua_stubs(const fs::path& folder);  // both, into it. Throws std::runtime_error

}  // namespace mason::editor::uidoc
