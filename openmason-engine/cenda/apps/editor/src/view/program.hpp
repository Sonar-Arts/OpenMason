// A GL program from embedded sources.
#pragma once

#include <string>

namespace mason::editor {

// geometry may be "". Throws std::runtime_error with the compiler's words.
unsigned build_program(const char* what, const std::string& vertex, const std::string& geometry, const std::string& fragment);

}  // namespace mason::editor
