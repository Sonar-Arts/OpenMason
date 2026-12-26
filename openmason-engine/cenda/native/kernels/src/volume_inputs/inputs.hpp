// Shared by the volume inputs (mason/volume_inputs.h).
#pragma once

#include "mason/volume_inputs.h"

#include "../render/gl_api.hpp"

#include <array>
#include <cstdint>
#include <string>

namespace mason::volume_inputs {

namespace gl = cenda::gl;

struct Format {
    gl::GLenum internal;
    gl::GLenum layout;
    gl::GLenum type;
    int32_t cell_bytes;   // in host memory
    int32_t texel_bytes;  // on the GPU
};

// Null for an unknown format.
const Format* format_of(int32_t format);

int32_t fail(int32_t code, const std::string& why);

// Texture bindings and unpacking of the active unit, put back at the end of the scope.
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
    std::array<gl::GLint, 4> unpack_{};
};

}  // namespace mason::volume_inputs
