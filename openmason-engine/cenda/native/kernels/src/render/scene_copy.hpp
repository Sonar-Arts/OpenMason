// A copy of the bound draw framebuffer's colour and depth in samplable textures, for passes that
// shade from the scene behind or around them (water, underwater). Shared by the render passes.
#pragma once

#include "gl_api.hpp"

namespace cenda::render {

struct SceneCopy {
    // The depth texture's format follows the source's (a depth blit needs identical depth and
    // stencil formats on both sides).
    gl::GLuint depth_texture = 0;
    gl::GLuint depth_fbo = 0;
    gl::GLenum depth_format = 0;
    gl::GLenum depth_attached_format = 0;
    gl::GLuint color_texture = 0;
    gl::GLuint color_fbo = 0;
    gl::GLsizei width = 0;
    gl::GLsizei height = 0;
    // Whether the driver accepts a depth blit from the default framebuffer into a depth-stencil
    // texture: probed on the first one, a plain copy from then on if it does not.
    bool default_blit_supported = true;
    bool default_blit_probed = false;

    // Copies the bound draw framebuffer's colour and depth (the rectangle `vp`: x, y, width,
    // height) and leaves the copies bound on texture units `depth_unit` and `color_unit` (the
    // active unit is left on `color_unit`). The framebuffer bindings are restored.
    void copy(const gl::GLint vp[4], int depth_unit, int color_unit);
    // The depth alone, left bound on `depth_unit` (the active unit is left on it): for a pass
    // that shades from the scene's depth and never reads its colour (the volumetrics pass).
    void copy_depth(const gl::GLint vp[4], int depth_unit);
    // The colour alone, left bound on `color_unit` (the active unit is left on it): for a caller
    // whose depth copy is still current (the frame graph).
    void copy_color(const gl::GLint vp[4], int color_unit);
    // Deletes the textures and framebuffers.
    void release();

private:
    void allocate_depth(gl::GLenum format, gl::GLsizei w, gl::GLsizei h);
    void allocate_color(gl::GLsizei w, gl::GLsizei h);
    void blit_depth(const gl::GLint vp[4]);
    void depth_part(const gl::GLint rect[4], bool resized, gl::GLint draw_fbo, int depth_unit);
    void color_part(const gl::GLint rect[4], bool resized, int color_unit);
};

}  // namespace cenda::render
