// The static check of a code-behind module, without running it: syntax, members the `ui` API does not have, events that
// are none, and hooks that are spelled wrong.
#pragma once

#include "script.hpp"

#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace mason::ui::author {

inline constexpr int kUiApi = 1;  // the version of the API below: what a manifest's "uiApi" counts

// The `ui` API as authors see it: completion, the LuaLS stubs and the check read this one table. The functions are
// prelude.lua's; a new one needs a row here (ui_author_checks_test compares them).
struct ApiMember {
    std::string_view owner;  // "ui", "ui.Element", "ui.Canvas", "ui.Handle", "ui.Event"; "module": the hooks a script defines
    std::string_view name;
    std::string_view params;   // as LuaLS has them, "name type" separated by commas; "?" at the end: optional
    std::string_view returns;  // or a field's type; empty: nothing
    std::string_view doc;
    bool field = false;
};
std::span<const ApiMember> script_api();

std::vector<ScriptDiagnostic> check_script(const std::string& source, const std::string& chunk);

}  // namespace mason::ui::author
