// Small GL helpers shared by the render passes: the per-thread error text, shader programs,
// the fullscreen triangle and float colour targets. Each mirrors the Java engine object it
// replaced (ShaderProgram, FullscreenQuad, RenderTarget) in the GL calls it makes.
#pragma once

#include "gl_api.hpp"

#include <array>
#include <string>

namespace cenda::render {

void set_error(const std::string& text);
void clear_error();
const char* last_error();

// True when GL is loaded; otherwise records the error and returns false.
bool require_gl();

// Compiles and links a vertex + fragment program. Returns 0 (and records the log) on failure.
gl::GLuint link_program(const char* vert, const char* frag, const char* label);

// Sets a uniform on the CURRENT program by name; a name the program lacks is skipped, as GL
// itself skips location -1.
void uniform1f(gl::GLuint program, const char* name, float v);
void uniform1i(gl::GLuint program, const char* name, int v);
void uniform3f(gl::GLuint program, const char* name, const float v[3]);

// Column-major 4x4 inverse (general); false when the matrix is singular.
bool invert4(const float m[16], float out[16]);

// One oversized triangle ((-1,-1), (3,-1), (-1,3)) at attribute 0, as FullscreenQuad.
struct FullscreenTriangle {
    gl::GLuint vao = 0;
    gl::GLuint vbo = 0;
    bool create();      // restores the bindings it changes
    void draw() const;  // binds its VAO, draws, unbinds the VAO
    void destroy();
};

// A framebuffer with one colour texture (no depth), linear filtering, clamped to the edge, as
// RenderTarget(width, height, false, internalFormat) for a float RGBA format.
struct ColorTarget {
    gl::GLuint fbo = 0;
    gl::GLuint texture = 0;
    gl::GLsizei width = 0;
    gl::GLsizei height = 0;
    bool create(gl::GLsizei w, gl::GLsizei h, gl::GLenum internal_format);  // restores the bindings it changes
    void bind() const;  // binds the framebuffer for drawing and sets the viewport to its size
    void destroy();
};

// Texture bindings and unpacking of the active unit, put back at the end of the scope. Inside it, uploads read
// tightly packed host memory. TEXTURE_2D, TEXTURE_3D or TEXTURE_2D_ARRAY.
class TextureScope {
public:
    explicit TextureScope(gl::GLenum target);
    ~TextureScope();
    TextureScope(const TextureScope&) = delete;
    TextureScope& operator=(const TextureScope&) = delete;

private:
    gl::GLenum target_;
    gl::GLint texture_ = 0;
    gl::GLint unpack_buffer_ = 0;
    std::array<gl::GLint, 6> unpack_{};
};

}  // namespace cenda::render
