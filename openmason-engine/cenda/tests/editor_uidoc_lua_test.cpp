// What the script panel offers while somebody types, and the files for other editors (uidoc/lua_help.hpp).

#include "uidoc/lua_help.hpp"

#include <cstdio>

using namespace mason::editor;
using namespace mason::editor::uidoc;

namespace {

int failures = 0;
#define CHECK(cond)                                                         \
    do {                                                                    \
        if (!(cond)) {                                                      \
            std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                     \
        }                                                                   \
    } while (0)

bool offers(std::string_view line, std::string_view name) {
    for (const auto* m : complete_lua(line).members) {
        if (m->name == name) return true;
    }
    return false;
}

void completion() {
    CHECK(offers("  ui.", "log") && offers("x = ui.LO", "log") && complete_lua("x = ui.LO").prefix == 2);
    CHECK(offers("f(ui.l", "log") && !offers("gui.l", "log") && !offers("ui.log(", "log"));
    CHECK(offers("  el:set", "setText") && offers("get(name):set", "setText") && offers("a1:", "setText"));
    CHECK(!offers("get(\"x\"):set", "setText") && !offers("1:set", "setText") && !offers(":set", "setText"));
    CHECK(offers("function M.on_", "on_open") && offers("  function on", "on_open") && offers("function ", "on_open"));
    CHECK(!offers("local function on", "on_open") && !offers("function", "on_open") && !offers("function M.x.on", "on_open"));
    CHECK(complete_lua("").members.empty() && complete_lua("local x").members.empty());
    // A word that is finished needs no help, unless others begin like it.
    CHECK(complete_lua("function M.on_open").members.empty());
    // "ui.Element", "ui.Canvas" and "ui.Handle" may have a method of the same name: it stands there once.
    const Completion all = complete_lua("x:");
    for (std::size_t i = 0; i < all.members.size(); i++) {
        for (std::size_t k = 0; k < i; k++) CHECK(all.members[i]->name != all.members[k]->name);
    }
    CHECK(signature({"ui", "f", "a string, b integer?", "boolean", "", false}) == "f(a string, b integer?) -> boolean");
    CHECK(signature({"ui", "f", "", "", "", false}) == "f()" && signature({"ui.Event", "x", "", "number", "", true}) == "x: number");
}

// The Java editor wrote the fixture. When the API gets a new member, write it anew from here: editor_uidoc_lua <folder>.
void stubs() {
    const auto recorded = read_file(fs::path(MASON_EDITOR_FIXTURES) / "uidoc" / "ui.d.lua");
    CHECK(recorded && lua_stubs() == *recorded);
}

}  // namespace

int main(int argc, char** argv) {
    if (argc > 1) return write_lua_stubs(argv[1]), 0;
    completion();
    stubs();
    return failures == 0 ? 0 : 1;
}
