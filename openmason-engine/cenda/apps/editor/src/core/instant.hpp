// The time as Java writes it into files.
#pragma once

#include <string>

namespace mason::editor {

std::string instant_now();  // as java.time.Instant prints it: with 0, 3, 6 or 9 digits of a second

}  // namespace mason::editor
