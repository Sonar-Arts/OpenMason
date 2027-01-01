// What the shadow passes render into: a depth texture array with its framebuffer, and the GL state a pass
// puts back when it is done.
#pragma once

#include "../render/gl_api.hpp"

#include <cstdint>

namespace mason::shadow {

namespace gl = cenda::gl;

// A DEPTH_COMPONENT24 array sampled through sampler2DArrayShadow (LEQUAL, linear); outside it everything is lit.
struct DepthLayers {
    gl::GLuint texture = 0;
    gl::GLuint fbo = 0;
    int32_t resolution = 0;
    int32_t layers = 0;
    bool checked = false;

    // `pass` names it to the state guard. Restores the bindings it changes.
    bool create(int32_t resolution, int32_t layers, const char* pass);
    // Binds the framebuffer (draw + read) on `layer`, viewport = the layer. False when it is incomplete.
    bool bind_layer(int32_t layer);
    void destroy();
};

// Framebuffers, viewport, program, vertex array, active texture, depth, depth clamp, blend, culling and polygon offset.
struct SavedPassState {
    void save();
    void restore() const;

private:
    gl::GLint draw_fbo = 0, read_fbo = 0, program = 0, vao = 0, active_texture = 0, depth_func = 0;
    gl::GLint viewport[4] = {};
    gl::GLboolean depth_mask = 0;
    bool depth_test = false, blend = false, cull = false, offset = false, clamp = false;
    gl::GLfloat offset_factor = 0.0f, offset_units = 0.0f;
};

// The state every shadow pass draws depth in: test LESS, writes on, no blending, both sides of a face (thin
// foliage must occlude), pushed away from the light by the polygon offset.
// `clamp`: what lies nearer to the light than the view is flattened onto its near plane instead of cut away, so it
// still casts. For parallel light only: a perspective view would also draw what lies behind the light.
void set_depth_state(float offset_factor, float offset_units, bool clamp);

}  // namespace mason::shadow
