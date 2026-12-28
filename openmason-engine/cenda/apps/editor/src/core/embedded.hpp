// Files compiled into the editor (CMakeLists.txt lists them): it is one binary, wherever it runs.
#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace mason::editor {

// By the name CMakeLists.txt gives it ("/shaders/model/lit.vert", "/fonts/JetBrainsMono-Regular.ttf").
std::optional<std::string_view> embedded_file(std::string_view name);
// GLSL with its #include "/shaders/..." lines filled in, as the engine's Java loader does it. Throws std::runtime_error for a
// file that is not there.
std::string shader_source(std::string_view name);

}  // namespace mason::editor
