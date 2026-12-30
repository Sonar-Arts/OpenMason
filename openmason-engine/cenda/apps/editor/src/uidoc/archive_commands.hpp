// openmason validate | pack | unpack | upgrade | export | import: UI archives without an editor, a window or a desktop.
#pragma once

#include <iosfwd>
#include <span>
#include <string>

namespace mason::editor::uidoc {

// These arguments are for it: the first one is a command.
bool wants_archives(std::span<const std::string> arguments);
// The exit code: 0, 1 for input that is not valid or cannot be read or written (why is in `err`), 2 for a call that is not one.
int run_archives(std::span<const std::string> arguments, std::ostream& out, std::ostream& err);

}  // namespace mason::editor::uidoc
