// openmason --script x.lua --out x.omo: a script without an editor, a window or a desktop.
#pragma once

#include <iosfwd>
#include <span>
#include <string>

namespace mason::editor::script {

// These arguments are for it.
bool wants_headless(std::span<const std::string> arguments);
// The exit code: 0, or 1 when something was wrong; then nothing is written.
int run_headless(std::span<const std::string> arguments, std::ostream& out, std::ostream& err);

}  // namespace mason::editor::script
