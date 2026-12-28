#include "view/program.hpp"

#include "view/gl.hpp"

#include <stdexcept>

namespace mason::editor {

unsigned build_program(const char* what, const std::string& vertex, const std::string& geometry, const std::string& fragment) {
    const unsigned program = glCreateProgram();
    char log[2048] = "";
    int ok = 0;
    const std::pair<GLenum, const std::string*> stages[] = {
        {GL_VERTEX_SHADER, &vertex}, {GL_GEOMETRY_SHADER, &geometry}, {GL_FRAGMENT_SHADER, &fragment}};
    for (const auto& [kind, source] : stages) {
        if (source->empty()) continue;
        const unsigned shader = glCreateShader(kind);
        const char* text = source->c_str();
        glShaderSource(shader, 1, &text, nullptr);
        glCompileShader(shader);
        glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
        if (!ok) glGetShaderInfoLog(shader, sizeof log, nullptr, log);
        else glAttachShader(program, shader);
        glDeleteShader(shader);
        if (!ok) break;
    }
    if (ok) {
        glLinkProgram(program);
        glGetProgramiv(program, GL_LINK_STATUS, &ok);
        if (!ok) glGetProgramInfoLog(program, sizeof log, nullptr, log);
    }
    if (!ok) {
        glDeleteProgram(program);
        throw std::runtime_error(std::string(what) + " shader: " + log);
    }
    return program;
}

}  // namespace mason::editor
