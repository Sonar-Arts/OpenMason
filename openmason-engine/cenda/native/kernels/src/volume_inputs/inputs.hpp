// Shared by the volume inputs (mason/volume_inputs.h).
#pragma once

#include "mason/volume_inputs.h"

#include "../render/gl_api.hpp"
#include "../render/gl_util.hpp"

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

using cenda::render::TextureScope;

}  // namespace mason::volume_inputs
