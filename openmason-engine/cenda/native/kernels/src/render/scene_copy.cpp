// The scene copy shared by the render passes (scene_copy.hpp).

#include "scene_copy.hpp"

namespace cenda::render {

namespace {

gl::GLint attachment_parameter(gl::GLenum attachment, gl::GLenum pname) {
    gl::GLint value = 0;
    gl::api().glGetFramebufferAttachmentParameteriv(gl::READ_FRAMEBUFFER, attachment, pname, &value);
    return value;
}

// The texture format a depth blit from the read framebuffer `fbo` needs: 24-bit depth, or 24/8
// depth-stencil. NONE when the source is neither, which falls back to a plain copy.
gl::GLenum blit_format(gl::GLint fbo) {
    gl::GLenum depth = fbo == 0 ? gl::DEPTH : gl::DEPTH_ATTACHMENT;
    gl::GLenum stencil = fbo == 0 ? gl::STENCIL : gl::STENCIL_ATTACHMENT;
    if (attachment_parameter(depth, gl::FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE) == static_cast<gl::GLint>(gl::NONE)
        || attachment_parameter(depth, gl::FRAMEBUFFER_ATTACHMENT_DEPTH_SIZE) != 24) {
        return gl::NONE;
    }
    gl::GLint stencil_bits =
        attachment_parameter(stencil, gl::FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE) == static_cast<gl::GLint>(gl::NONE)
            ? 0
            : attachment_parameter(stencil, gl::FRAMEBUFFER_ATTACHMENT_STENCIL_SIZE);
    if (stencil_bits == 0) return gl::DEPTH_COMPONENT24;
    if (stencil_bits == 8) return gl::DEPTH24_STENCIL8;
    return gl::NONE;
}

}  // namespace

// (Re)allocates the depth copy in `format`, bound on the active unit.
void SceneCopy::allocate_depth(gl::GLenum format, gl::GLsizei w, gl::GLsizei h) {
    const gl::Api& g = gl::api();
    bool packed = format == gl::DEPTH24_STENCIL8;
    g.glTexImage2D(gl::TEXTURE_2D, 0, static_cast<gl::GLint>(format), w, h, 0,
                   packed ? gl::DEPTH_STENCIL : gl::DEPTH_COMPONENT,
                   packed ? gl::UNSIGNED_INT_24_8 : gl::UNSIGNED_INT, nullptr);
    g.glTexParameteri(gl::TEXTURE_2D, gl::TEXTURE_MIN_FILTER, static_cast<gl::GLint>(gl::NEAREST));
    g.glTexParameteri(gl::TEXTURE_2D, gl::TEXTURE_MAG_FILTER, static_cast<gl::GLint>(gl::NEAREST));
    g.glTexParameteri(gl::TEXTURE_2D, gl::TEXTURE_WRAP_S, static_cast<gl::GLint>(gl::CLAMP_TO_EDGE));
    g.glTexParameteri(gl::TEXTURE_2D, gl::TEXTURE_WRAP_T, static_cast<gl::GLint>(gl::CLAMP_TO_EDGE));
    depth_format = format;
}

void SceneCopy::allocate_color(gl::GLsizei w, gl::GLsizei h) {
    const gl::Api& g = gl::api();
    g.glTexImage2D(gl::TEXTURE_2D, 0, static_cast<gl::GLint>(gl::RGBA16F), w, h, 0, gl::RGBA, gl::FLOAT,
                   nullptr);
    g.glTexParameteri(gl::TEXTURE_2D, gl::TEXTURE_MIN_FILTER, static_cast<gl::GLint>(gl::LINEAR));
    g.glTexParameteri(gl::TEXTURE_2D, gl::TEXTURE_MAG_FILTER, static_cast<gl::GLint>(gl::LINEAR));
    g.glTexParameteri(gl::TEXTURE_2D, gl::TEXTURE_WRAP_S, static_cast<gl::GLint>(gl::CLAMP_TO_EDGE));
    g.glTexParameteri(gl::TEXTURE_2D, gl::TEXTURE_WRAP_T, static_cast<gl::GLint>(gl::CLAMP_TO_EDGE));
}

// Blits the read framebuffer's depth into the depth copy (the draw framebuffer binding is
// the caller's to restore).
void SceneCopy::blit_depth(const gl::GLint vp[4]) {
    const gl::Api& g = gl::api();
    if (depth_fbo == 0) g.glGenFramebuffers(1, &depth_fbo);
    g.glBindFramebuffer(gl::DRAW_FRAMEBUFFER, depth_fbo);
    if (depth_attached_format != depth_format) {
        // Re-point the attachment: a depth-stencil texture goes on the combined point, so
        // the stencil formats match too.
        g.glFramebufferTexture2D(gl::DRAW_FRAMEBUFFER, gl::DEPTH_STENCIL_ATTACHMENT, gl::TEXTURE_2D, 0, 0);
        g.glFramebufferTexture2D(gl::DRAW_FRAMEBUFFER,
                                 depth_format == gl::DEPTH24_STENCIL8 ? gl::DEPTH_STENCIL_ATTACHMENT
                                                                      : gl::DEPTH_ATTACHMENT,
                                 gl::TEXTURE_2D, depth_texture, 0);
        g.glDrawBuffer(gl::NONE);
        depth_attached_format = depth_format;
    }
    g.glBlitFramebuffer(vp[0], vp[1], vp[0] + vp[2], vp[1] + vp[3], 0, 0, vp[2], vp[3], gl::DEPTH_BUFFER_BIT,
                        gl::NEAREST);
}

void SceneCopy::depth_part(const gl::GLint rect[4], bool resized, gl::GLint draw_fbo, int depth_unit) {
    const gl::Api& g = gl::api();
    const gl::GLsizei w = rect[2];
    const gl::GLsizei h = rect[3];
    // Depth. A blit, not glCopyTexSubImage2D, whenever the formats allow it: NVIDIA's driver
    // (595.x) intermittently faults the GPU channel on a depth-to-depth-texture copy while the
    // host streams meshes; the blit path never did.
    gl::GLenum source = (draw_fbo != 0 || default_blit_supported) ? blit_format(draw_fbo) : gl::NONE;
    gl::GLenum wanted = source != gl::NONE ? source : gl::DEPTH_COMPONENT24;
    g.glActiveTexture(gl::TEXTURE0 + static_cast<gl::GLenum>(depth_unit));
    if (depth_texture == 0) g.glGenTextures(1, &depth_texture);
    g.glBindTexture(gl::TEXTURE_2D, depth_texture);
    if (resized || wanted != depth_format) allocate_depth(wanted, w, h);
    if (source == gl::NONE) {
        g.glCopyTexSubImage2D(gl::TEXTURE_2D, 0, 0, 0, rect[0], rect[1], w, h);
    } else if (draw_fbo == 0 && !default_blit_probed) {
        while (g.glGetError() != gl::NO_ERROR_) {
            // drain, so the check below sees only the blit
        }
        blit_depth(rect);
        default_blit_probed = true;
        if (g.glGetError() != gl::NO_ERROR_) {
            default_blit_supported = false;
            g.glBindFramebuffer(gl::DRAW_FRAMEBUFFER, static_cast<gl::GLuint>(draw_fbo));
            allocate_depth(gl::DEPTH_COMPONENT24, w, h);
            g.glCopyTexSubImage2D(gl::TEXTURE_2D, 0, 0, 0, rect[0], rect[1], w, h);
        }
    } else {
        blit_depth(rect);
    }
}

void SceneCopy::copy_depth(const gl::GLint vp[4], int depth_unit) {
    const gl::Api& g = gl::api();
    gl::GLint draw_fbo = 0;
    gl::GLint read_fbo = 0;
    g.glGetIntegerv(gl::DRAW_FRAMEBUFFER_BINDING, &draw_fbo);
    g.glGetIntegerv(gl::READ_FRAMEBUFFER_BINDING, &read_fbo);
    g.glBindFramebuffer(gl::READ_FRAMEBUFFER, static_cast<gl::GLuint>(draw_fbo));
    gl::GLsizei w = vp[2] > 1 ? vp[2] : 1;
    gl::GLsizei h = vp[3] > 1 ? vp[3] : 1;
    bool resized = w != width || h != height;
    const gl::GLint rect[4] = {vp[0], vp[1], w, h};
    depth_part(rect, resized, draw_fbo, depth_unit);
    if (resized && color_texture != 0) {
        // The colour copy is now the wrong size: the next copy() reallocates it.
        g.glDeleteTextures(1, &color_texture);
        color_texture = 0;
    }
    width = w;
    height = h;
    g.glBindFramebuffer(gl::DRAW_FRAMEBUFFER, static_cast<gl::GLuint>(draw_fbo));
    g.glBindFramebuffer(gl::READ_FRAMEBUFFER, static_cast<gl::GLuint>(read_fbo));
}

// Colour: always a blit (colour blits convert between formats). The draw framebuffer binding is
// the caller's to restore.
void SceneCopy::color_part(const gl::GLint rect[4], bool resized, int color_unit) {
    const gl::Api& g = gl::api();
    const gl::GLsizei w = rect[2];
    const gl::GLsizei h = rect[3];
    g.glActiveTexture(gl::TEXTURE0 + static_cast<gl::GLenum>(color_unit));
    bool new_color = color_texture == 0;
    if (new_color) g.glGenTextures(1, &color_texture);
    g.glBindTexture(gl::TEXTURE_2D, color_texture);
    if (resized || new_color) allocate_color(w, h);
    if (color_fbo == 0) g.glGenFramebuffers(1, &color_fbo);
    g.glBindFramebuffer(gl::DRAW_FRAMEBUFFER, color_fbo);
    if (resized || new_color) {
        g.glFramebufferTexture2D(gl::DRAW_FRAMEBUFFER, gl::COLOR_ATTACHMENT0, gl::TEXTURE_2D, color_texture, 0);
    }
    g.glBlitFramebuffer(rect[0], rect[1], rect[0] + w, rect[1] + h, 0, 0, w, h,
                        gl::COLOR_BUFFER_BIT, gl::NEAREST);
}

void SceneCopy::copy_color(const gl::GLint vp[4], int color_unit) {
    const gl::Api& g = gl::api();
    gl::GLint draw_fbo = 0;
    gl::GLint read_fbo = 0;
    g.glGetIntegerv(gl::DRAW_FRAMEBUFFER_BINDING, &draw_fbo);
    g.glGetIntegerv(gl::READ_FRAMEBUFFER_BINDING, &read_fbo);
    g.glBindFramebuffer(gl::READ_FRAMEBUFFER, static_cast<gl::GLuint>(draw_fbo));
    gl::GLsizei w = vp[2] > 1 ? vp[2] : 1;
    gl::GLsizei h = vp[3] > 1 ? vp[3] : 1;
    bool resized = w != width || h != height;
    const gl::GLint rect[4] = {vp[0], vp[1], w, h};
    color_part(rect, resized, color_unit);
    if (resized) depth_format = 0;  // the depth copy is the wrong size: the next copy reallocates it
    width = w;
    height = h;
    g.glBindFramebuffer(gl::DRAW_FRAMEBUFFER, static_cast<gl::GLuint>(draw_fbo));
    g.glBindFramebuffer(gl::READ_FRAMEBUFFER, static_cast<gl::GLuint>(read_fbo));
}

void SceneCopy::copy(const gl::GLint vp[4], int depth_unit, int color_unit) {
    const gl::Api& g = gl::api();
    gl::GLint draw_fbo = 0;
    gl::GLint read_fbo = 0;
    g.glGetIntegerv(gl::DRAW_FRAMEBUFFER_BINDING, &draw_fbo);
    g.glGetIntegerv(gl::READ_FRAMEBUFFER_BINDING, &read_fbo);
    g.glBindFramebuffer(gl::READ_FRAMEBUFFER, static_cast<gl::GLuint>(draw_fbo));

    gl::GLsizei w = vp[2] > 1 ? vp[2] : 1;
    gl::GLsizei h = vp[3] > 1 ? vp[3] : 1;
    bool resized = w != width || h != height;
    const gl::GLint rect[4] = {vp[0], vp[1], w, h};

    depth_part(rect, resized, draw_fbo, depth_unit);
    color_part(rect, resized, color_unit);

    width = w;
    height = h;
    g.glBindFramebuffer(gl::DRAW_FRAMEBUFFER, static_cast<gl::GLuint>(draw_fbo));
    g.glBindFramebuffer(gl::READ_FRAMEBUFFER, static_cast<gl::GLuint>(read_fbo));
}

void SceneCopy::release() {
    const gl::Api& g = gl::api();
    if (depth_fbo != 0) g.glDeleteFramebuffers(1, &depth_fbo);
    if (color_fbo != 0) g.glDeleteFramebuffers(1, &color_fbo);
    if (depth_texture != 0) g.glDeleteTextures(1, &depth_texture);
    if (color_texture != 0) g.glDeleteTextures(1, &color_texture);
    depth_fbo = color_fbo = depth_texture = color_texture = 0;
    depth_format = depth_attached_format = 0;
    width = height = 0;
}

}  // namespace cenda::render
