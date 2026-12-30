// Shader programs inside the library (the C ABI is mason/program.h): what every pass compiles and links its GLSL with.
#pragma once

#include "../render/gl_api.hpp"

#include <span>
#include <string>
#include <string_view>

namespace mason::program {

namespace gl = cenda::gl;

// Compiles one stage. 0 on failure, and `why` gets what the driver says, with the file and line its lines came from.
gl::GLuint compile(gl::GLenum type, std::string_view text, std::string& why);

// Links the stages into `program` and deletes them, linked or not. Zeros among them are skipped.
bool link(gl::GLuint program, std::span<const gl::GLuint> stages, std::string& why);

struct Stage {
    gl::GLenum type;
    std::string_view text;
};

// A program of its stages. 0 on failure; `why` says which stage.
gl::GLuint build(std::span<const Stage> stages, std::string& why);

const char* stage_name(gl::GLenum type);

// ---- the lines of the sources this library spliced (source.cpp) ----

// A compiler's log about `text`, each line that names one of the text's lines prefixed with the file and line that one came
// from. Lines nobody spliced stay as they are.
std::string locate(std::string_view text, const std::string& log);

}  // namespace mason::program
