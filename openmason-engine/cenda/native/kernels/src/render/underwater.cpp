// The underwater pass (cx_underwater_*, include/cenda/render.h; OpenMason #124): one full-screen
// pass that gives the finished scene what the water between each pixel and the eye does to its
// light. The optics are in /shaders/water/underwater.frag; this file owns the scene copies, the
// GL state, the uniforms, and the closed-form fog as a host-callable function (cx_underwater_fog)
// that the fragment stage mirrors.

#include "cenda/render.h"

#include "gl_guard.hpp"
#include "gl_util.hpp"
#include "scene_copy.hpp"

#include <cmath>
#include <new>

using namespace cenda;
using namespace cenda::render;

namespace {

bool valid(const cx_underwater_settings& s) {
    const float values[] = {s.extinction[0],     s.extinction[1],  s.extinction[2],   s.scatter_color[0],
                            s.scatter_color[1],  s.scatter_color[2], s.depth_falloff, s.min_light,
                            s.caustics_strength, s.caustics_scale, s.caustics_depth,  s.shaft_strength,
                            s.shaft_distance,    s.shaft_scale,    s.distortion,      s.pattern_period};
    for (float v : values) {
        if (!std::isfinite(v)) return false;
    }
    for (float e : s.extinction) {
        if (e < 0.0f) return false;
    }
    if (s.depth_falloff < 0.0f) return false;
    if (s.min_light < 0.0f || s.min_light > 1.0f) return false;
    if (s.shaft_steps < 0 || s.shaft_steps > 32) return false;
    if (!(s.pattern_period > 0.0f)) return false;
    return true;
}

// integral of exp(-a s) ds over [0, d]: d when a is 0, and well behaved for a < 0 too.
double decay_integral(double a, double d) {
    if (std::fabs(a * d) < 1e-5) return d;
    return -std::expm1(-a * d) / a;
}

float origin_residue(int64_t origin, float period) {
    double r = std::fmod(static_cast<double>(origin), static_cast<double>(period));
    if (r < 0.0) r += static_cast<double>(period);
    return static_cast<float>(r);
}

}  // namespace

struct cx_underwater {
    cx_underwater_settings settings{};
    FullscreenTriangle quad;
    gl::GLuint program = 0;
    SceneCopy scene;
    // The host's own scene copies (cx_underwater_set_scene), used instead of `scene`; 0 = none.
    gl::GLuint host_depth = 0;
    gl::GLuint host_color = 0;
};

extern "C" {

int32_t cx_underwater_settings_default(cx_underwater_settings* out) {
    clear_error();
    if (out == nullptr) {
        set_error("null settings");
        return CX_ERR_ARG;
    }
    cx_underwater_settings s{};
    s.extinction[0] = 0.14f;
    s.extinction[1] = 0.045f;
    s.extinction[2] = 0.028f;
    s.scatter_color[0] = 0.06f;
    s.scatter_color[1] = 0.30f;
    s.scatter_color[2] = 0.48f;
    s.depth_falloff = 0.058f;
    s.min_light = 0.06f;
    s.caustics_strength = 0.6f;
    s.caustics_scale = 0.55f;
    s.caustics_depth = 16.0f;
    s.shaft_strength = 0.35f;
    s.shaft_steps = 12;
    s.shaft_distance = 40.0f;
    s.shaft_scale = 0.22f;
    s.distortion = 0.0025f;
    s.pattern_period = 4096.0f;
    *out = s;
    return CX_OK;
}

int32_t cx_underwater_fog(const cx_underwater_settings* settings, float eye_depth, float dir_y, float distance,
                          float out_transmit[3], float out_inscatter[3]) {
    clear_error();
    if (settings == nullptr || out_transmit == nullptr || out_inscatter == nullptr || !valid(*settings)) {
        set_error("null or invalid underwater settings, or a null output");
        return CX_ERR_ARG;
    }
    double depth = std::fmax(static_cast<double>(eye_depth), 0.0);
    double dy = std::fmin(std::fmax(static_cast<double>(dir_y), -1.0), 1.0);
    double d = std::fmax(static_cast<double>(distance), 0.0);
    // The path is water only as far as the surface.
    if (dy > 1e-6) d = std::fmin(d, depth / dy);
    double k = static_cast<double>(settings->depth_falloff);
    double floor_light = static_cast<double>(settings->min_light);
    for (int c = 0; c < 3; c++) {
        double sigma = static_cast<double>(settings->extinction[c]);
        out_transmit[c] = static_cast<float>(std::exp(-sigma * d));
        // Light at depth z is floor + (1 - floor) exp(-k z); along the ray z = depth - dy s. Each
        // sample scatters sigma of it toward the eye and loses exp(-sigma s) on the way.
        double lit = floor_light * decay_integral(sigma, d)
                     + (1.0 - floor_light) * std::exp(-k * depth) * decay_integral(sigma - k * dy, d);
        out_inscatter[c] = static_cast<float>(sigma * lit);
    }
    return CX_OK;
}

cx_underwater* cx_underwater_create(const char* vert, const char* frag) {
    clear_error();
    if (vert == nullptr || frag == nullptr) {
        set_error("a shader source is missing");
        return nullptr;
    }
    if (!require_gl()) return nullptr;
    cx_underwater* u = new (std::nothrow) cx_underwater();
    if (u == nullptr) {
        set_error("out of memory");
        return nullptr;
    }
    cx_underwater_settings_default(&u->settings);
    const mason::StateGuard guard("underwater create");
    if (!u->quad.create()) {
        delete u;
        return nullptr;
    }
    u->program = link_program(vert, frag, "underwater");
    if (u->program == 0) {
        u->quad.destroy();
        delete u;
        return nullptr;
    }
    return u;
}

int32_t cx_underwater_set_settings(cx_underwater* u, const cx_underwater_settings* settings) {
    clear_error();
    if (u == nullptr || settings == nullptr) {
        set_error("null underwater pass or settings");
        return CX_ERR_ARG;
    }
    if (!valid(*settings)) {
        set_error("underwater settings out of range (shaft_steps 0..32, pattern_period > 0, min_light in "
                  "0..1, extinction and depth_falloff >= 0, finite values)");
        return CX_ERR_ARG;
    }
    u->settings = *settings;
    return CX_OK;
}

int32_t cx_underwater_get_settings(const cx_underwater* u, cx_underwater_settings* out) {
    clear_error();
    if (u == nullptr || out == nullptr) {
        set_error("null underwater pass or output");
        return CX_ERR_ARG;
    }
    *out = u->settings;
    return CX_OK;
}

int32_t cx_underwater_draw(cx_underwater* u, const cx_underwater_frame* frame) {
    return cx_underwater_draw_with(u, 0, frame);
}

int32_t cx_underwater_draw_with(cx_underwater* u, uint32_t host_program, const cx_underwater_frame* frame) {
    clear_error();
    if (u == nullptr || frame == nullptr) {
        set_error("null underwater pass or frame");
        return CX_ERR_ARG;
    }
    if (frame->scene_depth_unit < 0 || frame->scene_depth_unit > 79 || frame->scene_color_unit < 0
        || frame->scene_color_unit > 79 || frame->scene_depth_unit == frame->scene_color_unit) {
        set_error("the scene copies need two different texture units in 0..79");
        return CX_ERR_ARG;
    }
    float inv_projection[16];
    if (!invert4(frame->projection, inv_projection)) {
        set_error("the projection matrix is singular");
        return CX_ERR_ARG;
    }
    if (!require_gl()) return CX_ERR_GL;
    const mason::StateGuard guard("underwater");
    const gl::Api& g = gl::api();
    const cx_underwater_settings& s = u->settings;

    bool depth_test = g.glIsEnabled(gl::DEPTH_TEST) != 0;
    bool blend = g.glIsEnabled(gl::BLEND) != 0;
    bool cull = g.glIsEnabled(gl::CULL_FACE) != 0;
    gl::GLboolean depth_mask = 1;
    g.glGetBooleanv(gl::DEPTH_WRITEMASK, &depth_mask);
    gl::GLint program = 0;
    gl::GLint vertex_array = 0;
    gl::GLint active_unit = 0;
    gl::GLint depth_unit_texture = 0;
    gl::GLint color_unit_texture = 0;
    g.glGetIntegerv(gl::CURRENT_PROGRAM, &program);
    g.glGetIntegerv(gl::VERTEX_ARRAY_BINDING, &vertex_array);
    g.glGetIntegerv(gl::ACTIVE_TEXTURE, &active_unit);
    g.glActiveTexture(gl::TEXTURE0 + static_cast<gl::GLenum>(frame->scene_depth_unit));
    g.glGetIntegerv(gl::TEXTURE_BINDING_2D, &depth_unit_texture);
    g.glActiveTexture(gl::TEXTURE0 + static_cast<gl::GLenum>(frame->scene_color_unit));
    g.glGetIntegerv(gl::TEXTURE_BINDING_2D, &color_unit_texture);

    gl::GLint viewport[4] = {0, 0, 0, 0};
    g.glGetIntegerv(gl::VIEWPORT, viewport);
    if (u->host_depth != 0) {
        u->scene.release();
        g.glActiveTexture(gl::TEXTURE0 + static_cast<gl::GLenum>(frame->scene_depth_unit));
        g.glBindTexture(gl::TEXTURE_2D, u->host_depth);
        g.glActiveTexture(gl::TEXTURE0 + static_cast<gl::GLenum>(frame->scene_color_unit));
        g.glBindTexture(gl::TEXTURE_2D, u->host_color);
    } else {
        u->scene.copy(viewport, frame->scene_depth_unit, frame->scene_color_unit);
    }

    g.glDisable(gl::DEPTH_TEST);
    g.glDepthMask(gl::FALSE_);
    g.glDisable(gl::BLEND);
    g.glDisable(gl::CULL_FACE);
    const gl::GLuint p = host_program != 0 ? static_cast<gl::GLuint>(host_program) : u->program;
    g.glUseProgram(p);
    auto matrix = [&](const char* name, const float* m) {
        gl::GLint at = g.glGetUniformLocation(p, name);
        if (at >= 0) g.glUniformMatrix4fv(at, 1, gl::FALSE_, m);
    };
    matrix("uProjection", frame->projection);
    matrix("uInvProjection", inv_projection);
    matrix("uView", frame->view);
    uniform3f(p, "uCameraPos", frame->camera);
    const float residue[3] = {origin_residue(frame->origin[0], s.pattern_period),
                              origin_residue(frame->origin[1], s.pattern_period),
                              origin_residue(frame->origin[2], s.pattern_period)};
    uniform3f(p, "uRenderOrigin", residue);
    uniform1f(p, "uPatternPeriod", s.pattern_period);
    uniform1f(p, "uSurfaceY", frame->surface_y);
    uniform1f(p, "uTime", frame->time);
    uniform3f(p, "uSunDirection", frame->sun_direction);
    uniform3f(p, "uSunColor", frame->sun_color);
    uniform1f(p, "uAmbientLight", frame->ambient);
    uniform1i(p, "uSceneDepth", frame->scene_depth_unit);
    uniform1i(p, "uSceneColor", frame->scene_color_unit);
    uniform3f(p, "uExtinction", s.extinction);
    uniform3f(p, "uScatterColor", s.scatter_color);
    uniform1f(p, "uDepthFalloff", s.depth_falloff);
    uniform1f(p, "uMinLight", s.min_light);
    const float caustics[3] = {s.caustics_strength, s.caustics_scale, s.caustics_depth};
    uniform3f(p, "uCaustics", caustics);
    const float shafts[3] = {s.shaft_strength, s.shaft_distance, s.shaft_scale};
    uniform3f(p, "uShafts", shafts);
    uniform1i(p, "uShaftSteps", s.shaft_steps);
    uniform1f(p, "uDistortion", s.distortion);
    u->quad.draw();

    g.glUseProgram(static_cast<gl::GLuint>(program));
    g.glBindVertexArray(static_cast<gl::GLuint>(vertex_array));
    g.glActiveTexture(gl::TEXTURE0 + static_cast<gl::GLenum>(frame->scene_color_unit));
    g.glBindTexture(gl::TEXTURE_2D, static_cast<gl::GLuint>(color_unit_texture));
    g.glActiveTexture(gl::TEXTURE0 + static_cast<gl::GLenum>(frame->scene_depth_unit));
    g.glBindTexture(gl::TEXTURE_2D, static_cast<gl::GLuint>(depth_unit_texture));
    g.glActiveTexture(static_cast<gl::GLenum>(active_unit));
    if (depth_test) g.glEnable(gl::DEPTH_TEST);
    if (blend) g.glEnable(gl::BLEND);
    if (cull) g.glEnable(gl::CULL_FACE);
    g.glDepthMask(depth_mask);
    return CX_OK;
}

int32_t cx_underwater_set_scene(cx_underwater* u, uint32_t depth, uint32_t color) {
    clear_error();
    if (u == nullptr || (depth == 0) != (color == 0)) {
        set_error("null underwater pass, or only one of the two scene copies");
        return CX_ERR_ARG;
    }
    u->host_depth = depth;
    u->host_color = color;
    return CX_OK;
}

void cx_underwater_destroy(cx_underwater* u) {
    if (u == nullptr) return;
    if (gl::loaded()) {
        if (u->program != 0) gl::api().glDeleteProgram(u->program);
        u->quad.destroy();
        u->scene.release();
    }
    delete u;
}

}  // extern "C"
