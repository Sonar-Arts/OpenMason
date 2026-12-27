// GL helpers for the render passes (gl_util.hpp).

#include "gl_util.hpp"

#include <cmath>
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
    gl::GLint vertex_array = 0;
    gl::GLint array_buffer = 0;
    g.glGetIntegerv(gl::VERTEX_ARRAY_BINDING, &vertex_array);
    g.glGetIntegerv(gl::ARRAY_BUFFER_BINDING, &array_buffer);
    g.glGenVertexArrays(1, &vao);
    g.glBindVertexArray(vao);
    g.glGenBuffers(1, &vbo);
    g.glBindBuffer(gl::ARRAY_BUFFER, vbo);
    g.glBufferData(gl::ARRAY_BUFFER, static_cast<gl::GLsizeiptr>(sizeof(kVertices)), kVertices, gl::STATIC_DRAW);
    g.glVertexAttribPointer(0, 2, gl::FLOAT, gl::FALSE_, static_cast<gl::GLsizei>(2 * sizeof(float)), nullptr);
    g.glEnableVertexAttribArray(0);
    g.glBindVertexArray(static_cast<gl::GLuint>(vertex_array));
    g.glBindBuffer(gl::ARRAY_BUFFER, static_cast<gl::GLuint>(array_buffer));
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
    gl::GLint draw = 0;
    gl::GLint read = 0;
    gl::GLint bound = 0;
    g.glGetIntegerv(gl::DRAW_FRAMEBUFFER_BINDING, &draw);
    g.glGetIntegerv(gl::READ_FRAMEBUFFER_BINDING, &read);
    g.glGetIntegerv(gl::TEXTURE_BINDING_2D, &bound);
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
    g.glBindTexture(gl::TEXTURE_2D, static_cast<gl::GLuint>(bound));
    g.glBindFramebuffer(gl::DRAW_FRAMEBUFFER, static_cast<gl::GLuint>(draw));
    g.glBindFramebuffer(gl::READ_FRAMEBUFFER, static_cast<gl::GLuint>(read));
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
    g.glBindFramebuffer(gl::DRAW_FRAMEBUFFER, fbo);
    g.glViewport(0, 0, width, height);
}

void ColorTarget::destroy() {
    const gl::Api& g = gl::api();
    if (texture != 0) g.glDeleteTextures(1, &texture);
    if (fbo != 0) g.glDeleteFramebuffers(1, &fbo);
    texture = 0;
    fbo = 0;
}

// Column-major 4x4 inverse (general); false when the matrix is singular.
bool invert4(const float m[16], float out[16]) {
    double inv[16];
    double a[16];
    for (int i = 0; i < 16; i++) a[i] = static_cast<double>(m[i]);
    inv[0] = a[5] * a[10] * a[15] - a[5] * a[11] * a[14] - a[9] * a[6] * a[15] + a[9] * a[7] * a[14]
             + a[13] * a[6] * a[11] - a[13] * a[7] * a[10];
    inv[4] = -a[4] * a[10] * a[15] + a[4] * a[11] * a[14] + a[8] * a[6] * a[15] - a[8] * a[7] * a[14]
             - a[12] * a[6] * a[11] + a[12] * a[7] * a[10];
    inv[8] = a[4] * a[9] * a[15] - a[4] * a[11] * a[13] - a[8] * a[5] * a[15] + a[8] * a[7] * a[13]
             + a[12] * a[5] * a[11] - a[12] * a[7] * a[9];
    inv[12] = -a[4] * a[9] * a[14] + a[4] * a[10] * a[13] + a[8] * a[5] * a[14] - a[8] * a[6] * a[13]
              - a[12] * a[5] * a[10] + a[12] * a[6] * a[9];
    inv[1] = -a[1] * a[10] * a[15] + a[1] * a[11] * a[14] + a[9] * a[2] * a[15] - a[9] * a[3] * a[14]
             - a[13] * a[2] * a[11] + a[13] * a[3] * a[10];
    inv[5] = a[0] * a[10] * a[15] - a[0] * a[11] * a[14] - a[8] * a[2] * a[15] + a[8] * a[3] * a[14]
             + a[12] * a[2] * a[11] - a[12] * a[3] * a[10];
    inv[9] = -a[0] * a[9] * a[15] + a[0] * a[11] * a[13] + a[8] * a[1] * a[15] - a[8] * a[3] * a[13]
             - a[12] * a[1] * a[11] + a[12] * a[3] * a[9];
    inv[13] = a[0] * a[9] * a[14] - a[0] * a[10] * a[13] - a[8] * a[1] * a[14] + a[8] * a[2] * a[13]
              + a[12] * a[1] * a[10] - a[12] * a[2] * a[9];
    inv[2] = a[1] * a[6] * a[15] - a[1] * a[7] * a[14] - a[5] * a[2] * a[15] + a[5] * a[3] * a[14]
             + a[13] * a[2] * a[7] - a[13] * a[3] * a[6];
    inv[6] = -a[0] * a[6] * a[15] + a[0] * a[7] * a[14] + a[4] * a[2] * a[15] - a[4] * a[3] * a[14]
             - a[12] * a[2] * a[7] + a[12] * a[3] * a[6];
    inv[10] = a[0] * a[5] * a[15] - a[0] * a[7] * a[13] - a[4] * a[1] * a[15] + a[4] * a[3] * a[13]
              + a[12] * a[1] * a[7] - a[12] * a[3] * a[5];
    inv[14] = -a[0] * a[5] * a[14] + a[0] * a[6] * a[13] + a[4] * a[1] * a[14] - a[4] * a[2] * a[13]
              - a[12] * a[1] * a[6] + a[12] * a[2] * a[5];
    inv[3] = -a[1] * a[6] * a[11] + a[1] * a[7] * a[10] + a[5] * a[2] * a[11] - a[5] * a[3] * a[10]
             - a[9] * a[2] * a[7] + a[9] * a[3] * a[6];
    inv[7] = a[0] * a[6] * a[11] - a[0] * a[7] * a[10] - a[4] * a[2] * a[11] + a[4] * a[3] * a[10]
             + a[8] * a[2] * a[7] - a[8] * a[3] * a[6];
    inv[11] = -a[0] * a[5] * a[11] + a[0] * a[7] * a[9] + a[4] * a[1] * a[11] - a[4] * a[3] * a[9]
              - a[8] * a[1] * a[7] + a[8] * a[3] * a[5];
    inv[15] = a[0] * a[5] * a[10] - a[0] * a[6] * a[9] - a[4] * a[1] * a[10] + a[4] * a[2] * a[9]
              + a[8] * a[1] * a[6] - a[8] * a[2] * a[5];
    double det = a[0] * inv[0] + a[1] * inv[4] + a[2] * inv[8] + a[3] * inv[12];
    if (det == 0.0 || !std::isfinite(det)) return false;
    double scale = 1.0 / det;
    for (int i = 0; i < 16; i++) out[i] = static_cast<float>(inv[i] * scale);
    return true;
}

namespace {
constexpr std::array<gl::GLenum, 6> kUnpack = {gl::UNPACK_ALIGNMENT,   gl::UNPACK_ROW_LENGTH,   gl::UNPACK_SKIP_ROWS,
                                               gl::UNPACK_SKIP_PIXELS, gl::UNPACK_IMAGE_HEIGHT, gl::UNPACK_SKIP_IMAGES};

gl::GLenum binding_of(gl::GLenum target) {
    switch (target) {
        case gl::TEXTURE_3D: return gl::TEXTURE_BINDING_3D;
        case gl::TEXTURE_2D_ARRAY: return gl::TEXTURE_BINDING_2D_ARRAY;
        default: return gl::TEXTURE_BINDING_2D;
    }
}
}  // namespace

TextureScope::TextureScope(gl::GLenum target) : target_(target) {
    const gl::Api& g = gl::api();
    g.glGetIntegerv(binding_of(target), &texture_);
    g.glGetIntegerv(gl::PIXEL_UNPACK_BUFFER_BINDING, &unpack_buffer_);
    if (unpack_buffer_ != 0) g.glBindBuffer(gl::PIXEL_UNPACK_BUFFER, 0);
    for (size_t i = 0; i < kUnpack.size(); i++) {
        g.glGetIntegerv(kUnpack[i], &unpack_[i]);
        g.glPixelStorei(kUnpack[i], i == 0 ? 1 : 0);
    }
}

TextureScope::~TextureScope() {
    const gl::Api& g = gl::api();
    for (size_t i = 0; i < kUnpack.size(); i++) g.glPixelStorei(kUnpack[i], unpack_[i]);
    if (unpack_buffer_ != 0) g.glBindBuffer(gl::PIXEL_UNPACK_BUFFER, static_cast<gl::GLuint>(unpack_buffer_));
    g.glBindTexture(target_, static_cast<gl::GLuint>(texture_));
}

}  // namespace cenda::render
