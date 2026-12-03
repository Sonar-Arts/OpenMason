// GL helpers for the render passes (gl_util.hpp).

#include "gl_util.hpp"

#include <vector>

namespace cenda::render {

namespace {

thread_local std::string t_error;

std::string info_log(gl::GLuint object, bool program) {
    const gl::Api& g = gl::api();
    gl::GLint length = 0;
    if (program) {
        g.glGetProgramiv(object, gl::INFO_LOG_LENGTH, &length);
    } else {
        g.glGetShaderiv(object, gl::INFO_LOG_LENGTH, &length);
    }
    if (length <= 1) return {};
    std::vector<gl::GLchar> text(static_cast<size_t>(length));
    if (program) {
        g.glGetProgramInfoLog(object, length, nullptr, text.data());
    } else {
        g.glGetShaderInfoLog(object, length, nullptr, text.data());
    }
    return std::string(text.data());
}

gl::GLuint compile(gl::GLenum type, const char* source, const char* label) {
    const gl::Api& g = gl::api();
    gl::GLuint shader = g.glCreateShader(type);
    if (shader == 0) {
        set_error(std::string(label) + ": glCreateShader failed");
        return 0;
    }
    g.glShaderSource(shader, 1, &source, nullptr);
    g.glCompileShader(shader);
    gl::GLint ok = 0;
    g.glGetShaderiv(shader, gl::COMPILE_STATUS, &ok);
    if (ok == 0) {
        set_error(std::string(label) + (type == gl::VERTEX_SHADER ? " vertex" : " fragment")
                  + " shader failed to compile: " + info_log(shader, false));
        g.glDeleteShader(shader);
        return 0;
    }
    return shader;
}

gl::GLint location(gl::GLuint program, const char* name) {
    return gl::api().glGetUniformLocation(program, name);
}

}  // namespace

void set_error(const std::string& text) { t_error = text; }

void clear_error() { t_error.clear(); }

const char* last_error() { return t_error.c_str(); }

bool require_gl() {
    if (gl::loaded()) return true;
    set_error("GL is not loaded: call cx_gl_load with a current context first");
    return false;
}

gl::GLuint link_program(const char* vert, const char* frag, const char* label) {
    const gl::Api& g = gl::api();
    gl::GLuint vs = compile(gl::VERTEX_SHADER, vert, label);
    if (vs == 0) return 0;
    gl::GLuint fs = compile(gl::FRAGMENT_SHADER, frag, label);
    if (fs == 0) {
        g.glDeleteShader(vs);
        return 0;
    }
    gl::GLuint program = g.glCreateProgram();
    if (program == 0) {
        g.glDeleteShader(vs);
        g.glDeleteShader(fs);
        set_error(std::string(label) + ": glCreateProgram failed");
        return 0;
    }
    g.glAttachShader(program, vs);
    g.glAttachShader(program, fs);
    g.glLinkProgram(program);
    gl::GLint ok = 0;
    g.glGetProgramiv(program, gl::LINK_STATUS, &ok);
    g.glDetachShader(program, vs);
    g.glDetachShader(program, fs);
    g.glDeleteShader(vs);
    g.glDeleteShader(fs);
    if (ok == 0) {
        set_error(std::string(label) + " program failed to link: " + info_log(program, true));
        g.glDeleteProgram(program);
        return 0;
    }
    return program;
}

void uniform1f(gl::GLuint program, const char* name, float v) {
    gl::GLint at = location(program, name);
    if (at >= 0) gl::api().glUniform1f(at, v);
}

void uniform1i(gl::GLuint program, const char* name, int v) {
    gl::GLint at = location(program, name);
    if (at >= 0) gl::api().glUniform1i(at, v);
}

void uniform3f(gl::GLuint program, const char* name, const float v[3]) {
    gl::GLint at = location(program, name);
    if (at >= 0) gl::api().glUniform3f(at, v[0], v[1], v[2]);
}

bool FullscreenTriangle::create() {
    static constexpr float kVertices[] = {-1.0f, -1.0f, 3.0f, -1.0f, -1.0f, 3.0f};
    const gl::Api& g = gl::api();
    g.glGenVertexArrays(1, &vao);
    g.glBindVertexArray(vao);
    g.glGenBuffers(1, &vbo);
    g.glBindBuffer(gl::ARRAY_BUFFER, vbo);
    g.glBufferData(gl::ARRAY_BUFFER, static_cast<gl::GLsizeiptr>(sizeof(kVertices)), kVertices, gl::STATIC_DRAW);
    g.glVertexAttribPointer(0, 2, gl::FLOAT, gl::FALSE_, static_cast<gl::GLsizei>(2 * sizeof(float)), nullptr);
    g.glEnableVertexAttribArray(0);
    g.glBindVertexArray(0);
    g.glBindBuffer(gl::ARRAY_BUFFER, 0);
    if (vao == 0 || vbo == 0) {
        destroy();
        set_error("could not create the fullscreen triangle");
        return false;
    }
    return true;
}

void FullscreenTriangle::draw() const {
    const gl::Api& g = gl::api();
    g.glBindVertexArray(vao);
    g.glDrawArrays(gl::TRIANGLES, 0, 3);
    g.glBindVertexArray(0);
}

void FullscreenTriangle::destroy() {
    const gl::Api& g = gl::api();
    if (vao != 0) g.glDeleteVertexArrays(1, &vao);
    if (vbo != 0) g.glDeleteBuffers(1, &vbo);
    vao = 0;
    vbo = 0;
}

bool ColorTarget::create(gl::GLsizei w, gl::GLsizei h, gl::GLenum internal_format) {
    const gl::Api& g = gl::api();
    width = w;
    height = h;
    g.glGenFramebuffers(1, &fbo);
    g.glBindFramebuffer(gl::FRAMEBUFFER, fbo);
    g.glGenTextures(1, &texture);
    g.glBindTexture(gl::TEXTURE_2D, texture);
    g.glTexImage2D(gl::TEXTURE_2D, 0, static_cast<gl::GLint>(internal_format), w, h, 0, gl::RGBA, gl::FLOAT,
                   nullptr);
    g.glTexParameteri(gl::TEXTURE_2D, gl::TEXTURE_MIN_FILTER, static_cast<gl::GLint>(gl::LINEAR));
    g.glTexParameteri(gl::TEXTURE_2D, gl::TEXTURE_MAG_FILTER, static_cast<gl::GLint>(gl::LINEAR));
    g.glTexParameteri(gl::TEXTURE_2D, gl::TEXTURE_WRAP_S, static_cast<gl::GLint>(gl::CLAMP_TO_EDGE));
    g.glTexParameteri(gl::TEXTURE_2D, gl::TEXTURE_WRAP_T, static_cast<gl::GLint>(gl::CLAMP_TO_EDGE));
    g.glFramebufferTexture2D(gl::FRAMEBUFFER, gl::COLOR_ATTACHMENT0, gl::TEXTURE_2D, texture, 0);
    gl::GLenum status = g.glCheckFramebufferStatus(gl::FRAMEBUFFER);
    g.glBindTexture(gl::TEXTURE_2D, 0);
    g.glBindFramebuffer(gl::FRAMEBUFFER, 0);
    if (status != gl::FRAMEBUFFER_COMPLETE) {
        destroy();
        set_error("framebuffer incomplete (status " + std::to_string(status) + ", " + std::to_string(w) + "x"
                  + std::to_string(h) + ")");
        return false;
    }
    return true;
}

void ColorTarget::bind() const {
    const gl::Api& g = gl::api();
    g.glBindFramebuffer(gl::FRAMEBUFFER, fbo);
    g.glViewport(0, 0, width, height);
}

void ColorTarget::destroy() {
    const gl::Api& g = gl::api();
    if (texture != 0) g.glDeleteTextures(1, &texture);
    if (fbo != 0) g.glDeleteFramebuffers(1, &fbo);
    texture = 0;
    fbo = 0;
}

}  // namespace cenda::render
