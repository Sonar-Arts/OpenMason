// The Hi-Z pyramid (mason/cull.h): the farthest depth of the viewport at every scale, in one buffer.
#pragma once

#include "../compute/kernel.hpp"

#include <cstdint>
#include <string>

struct mcl_pyramid {
    mcl_pyramid() = default;
    ~mcl_pyramid() { destroy(); }
    mcl_pyramid(const mcl_pyramid&) = delete;
    mcl_pyramid& operator=(const mcl_pyramid&) = delete;

    // Builds the kernels; false (and why) when the driver refuses one.
    bool create(std::string& error);
    void from_framebuffer(cenda::gl::GLuint framebuffer, int32_t x, int32_t y, int32_t w, int32_t h, const float* vp);
    void from_texture(cenda::gl::GLuint depth, int32_t w, int32_t h, const float* vp);

    bool valid = false;
    int32_t width = 0;
    int32_t height = 0;
    int32_t levels = 0;
    cenda::gl::GLuint buffer = 0;
    float view_projection[16] = {};

private:
    void destroy();
    void copy_target(cenda::gl::GLenum format, int32_t w, int32_t h);
    void build(cenda::gl::GLuint depth, bool callers, int32_t w, int32_t h, const float* vp);

    mason::compute::Kernel seed_;
    mason::compute::Kernel reduce_;
    cenda::gl::GLuint sampler_ = 0;
    int64_t capacity_ = 0;
    cenda::gl::GLuint copy_fbo_ = 0;
    cenda::gl::GLuint copy_ = 0;
    cenda::gl::GLenum copy_format_ = 0;
    int32_t copy_width_ = 0;
    int32_t copy_height_ = 0;
};
