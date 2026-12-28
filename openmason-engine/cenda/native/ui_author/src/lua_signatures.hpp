// The functions of a Lua source that a graph may call: exported (a field of the table the module returns, or a global)
// and annotated for LuaLS right above.
//
//   --- Formats a score for the HUD.
//   ---@param points integer
//   ---@param prefix string?
//   ---@return string text
//   function M.format_score(points, prefix) ... end
#pragma once

#include "graph.hpp"

namespace mason::ui::author {

std::vector<LuaFunction> lua_signatures(std::string_view module, std::string_view source);
std::string_view stripped(std::string_view s);  // without white space around it
bool is_lua_identifier(std::string_view s);     // keywords included

}  // namespace mason::ui::author
