#include "depth_layers.hpp"

#include "../render/gl_guard.hpp"

namespace mason::shadow {

bool DepthLayers::create(int32_t res, int32_t count, const char* pass) {
    const gl::Api& g = gl::api();
    const mason::StateGuard guard(pass);
    resolution = res;
    layers = count;
    gl::GLint bound = 0;
    gl::GLint draw = 0;
    gl::GLint read = 0;
    g.glGetIntegerv(gl::TEXTURE_BINDING_2D_ARRAY, &bound);
    g.glGetIntegerv(gl::DRAW_FRAMEBUFFER_BINDING, &draw);
    g.glGetIntegerv(gl::READ_FRAMEBUFFER_BINDING, &read);
    g.glGenTextures(1, &texture);
    g.glGenFramebuffers(1, &fbo);
    if (texture == 0 || fbo == 0) return false;
    g.glBindTexture(gl::TEXTURE_2D_ARRAY, texture);
    g.glTexImage3D(gl::TEXTURE_2D_ARRAY, 0, static_cast<gl::GLint>(gl::DEPTH_COMPONENT24), res, res, count, 0,
                   gl::DEPTH_COMPONENT, gl::UNSIGNED_INT, nullptr);
    g.glTexParameteri(gl::TEXTURE_2D_ARRAY, gl::TEXTURE_MIN_FILTER, static_cast<gl::GLint>(gl::LINEAR));
    g.glTexParameteri(gl::TEXTURE_2D_ARRAY, gl::TEXTURE_MAG_FILTER, static_cast<gl::GLint>(gl::LINEAR));
    g.glTexParameteri(gl::TEXTURE_2D_ARRAY, gl::TEXTURE_WRAP_S, static_cast<gl::GLint>(gl::CLAMP_TO_BORDER));
    g.glTexParameteri(gl::TEXTURE_2D_ARRAY, gl::TEXTURE_WRAP_T, static_cast<gl::GLint>(gl::CLAMP_TO_BORDER));
    // Depth 1.0 at the border: comparisons against it always pass (lit).
    const float border[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    g.glTexParameterfv(gl::TEXTURE_2D_ARRAY, gl::TEXTURE_BORDER_COLOR, border);
    g.glTexParameteri(gl::TEXTURE_2D_ARRAY, gl::TEXTURE_COMPARE_MODE,
                      static_cast<gl::GLint>(gl::COMPARE_REF_TO_TEXTURE));
    g.glTexParameteri(gl::TEXTURE_2D_ARRAY, gl::TEXTURE_COMPARE_FUNC, static_cast<gl::GLint>(gl::LEQUAL));
    g.glBindTexture(gl::TEXTURE_2D_ARRAY, static_cast<gl::GLuint>(bound));
    g.glBindFramebuffer(gl::FRAMEBUFFER, fbo);
    g.glDrawBuffer(gl::NONE);
    g.glReadBuffer(gl::NONE);
    g.glBindFramebuffer(gl::DRAW_FRAMEBUFFER, static_cast<gl::GLuint>(draw));
    g.glBindFramebuffer(gl::READ_FRAMEBUFFER, static_cast<gl::GLuint>(read));
    return true;
}

bool DepthLayers::bind_layer(int32_t layer) {
    const gl::Api& g = gl::api();
    g.glBindFramebuffer(gl::FRAMEBUFFER, fbo);
    g.glFramebufferTextureLayer(gl::FRAMEBUFFER, gl::DEPTH_ATTACHMENT, texture, 0, layer);
    if (!checked) {
        checked = true;
        gl::GLenum status = g.glCheckFramebufferStatus(gl::FRAMEBUFFER);
        if (status != gl::FRAMEBUFFER_COMPLETE) return false;
    }
    g.glViewport(0, 0, resolution, resolution);
    return true;
}

void DepthLayers::destroy() {
    if (!gl::loaded()) return;
    const gl::Api& g = gl::api();
    if (fbo != 0) g.glDeleteFramebuffers(1, &fbo);
    if (texture != 0) g.glDeleteTextures(1, &texture);
    fbo = 0;
    texture = 0;
    checked = false;
}

void SavedPassState::save() {
    const gl::Api& g = gl::api();
    g.glGetIntegerv(gl::DRAW_FRAMEBUFFER_BINDING, &draw_fbo);
    g.glGetIntegerv(gl::READ_FRAMEBUFFER_BINDING, &read_fbo);
    g.glGetIntegerv(gl::CURRENT_PROGRAM, &program);
    g.glGetIntegerv(gl::VERTEX_ARRAY_BINDING, &vao);
    g.glGetIntegerv(gl::ACTIVE_TEXTURE, &active_texture);
    g.glGetIntegerv(gl::DEPTH_FUNC, &depth_func);
    g.glGetBooleanv(gl::DEPTH_WRITEMASK, &depth_mask);
    depth_test = g.glIsEnabled(gl::DEPTH_TEST) != 0;
    blend = g.glIsEnabled(gl::BLEND) != 0;
    cull = g.glIsEnabled(gl::CULL_FACE) != 0;
    offset = g.glIsEnabled(gl::POLYGON_OFFSET_FILL) != 0;
    clamp = g.glIsEnabled(gl::DEPTH_CLAMP) != 0;
    g.glGetFloatv(gl::POLYGON_OFFSET_FACTOR, &offset_factor);
    g.glGetFloatv(gl::POLYGON_OFFSET_UNITS, &offset_units);
    g.glGetIntegerv(gl::VIEWPORT, viewport);
}

namespace {

void set(gl::GLenum cap, bool on) {
    if (on) {
        gl::api().glEnable(cap);
    } else {
        gl::api().glDisable(cap);
    }
}

}  // namespace

void SavedPassState::restore() const {
    const gl::Api& g = gl::api();
    g.glBindFramebuffer(gl::DRAW_FRAMEBUFFER, static_cast<gl::GLuint>(draw_fbo));
    g.glBindFramebuffer(gl::READ_FRAMEBUFFER, static_cast<gl::GLuint>(read_fbo));
    g.glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
    g.glDepthFunc(static_cast<gl::GLenum>(depth_func));
    g.glDepthMask(depth_mask);
    set(gl::DEPTH_TEST, depth_test);
    set(gl::BLEND, blend);
    set(gl::CULL_FACE, cull);
    set(gl::POLYGON_OFFSET_FILL, offset);
    set(gl::DEPTH_CLAMP, clamp);
    g.glPolygonOffset(offset_factor, offset_units);
    g.glUseProgram(static_cast<gl::GLuint>(program));
    g.glBindVertexArray(static_cast<gl::GLuint>(vao));
    g.glActiveTexture(static_cast<gl::GLenum>(active_texture));
}

void set_depth_state(float offset_factor, float offset_units, bool clamp) {
    const gl::Api& g = gl::api();
    g.glEnable(gl::DEPTH_TEST);
    g.glDepthFunc(gl::LESS);
    g.glDepthMask(1);
    g.glDisable(gl::BLEND);
    g.glDisable(gl::CULL_FACE);
    g.glEnable(gl::POLYGON_OFFSET_FILL);
    g.glPolygonOffset(offset_factor, offset_units);
    set(gl::DEPTH_CLAMP, clamp);
}

}  // namespace mason::shadow
