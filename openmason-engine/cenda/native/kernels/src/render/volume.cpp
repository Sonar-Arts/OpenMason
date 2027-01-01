// The volumetrics pass (cx_volume_*, include/cenda/render.h; OpenMason #112): a ray-marched
// participating medium whose density is the host's GLSL. This file owns the GL side: the
// programs spliced from the engine's stages and the host's module, the light volume and its
// amortised bake, the march's targets and temporal history, the composite, and the GL state
// contract. What needs no context (splicing, addressing, the bake schedule) is volume_plan.cpp.

#include "cenda/render.h"

#include "gl_guard.hpp"
#include "gl_util.hpp"
#include "scene_copy.hpp"
#include "volume_plan.hpp"

#include <cmath>
#include <cstring>
#include <new>
#include <string>
#include <unordered_map>
#include <vector>

using namespace cenda;
using namespace cenda::render;
namespace vol = cenda::render::volume;

namespace {

constexpr int kMaxUnit = 79;

bool finite_all(const float* values, size_t count) {
    for (size_t i = 0; i < count; i++) {
        if (!std::isfinite(values[i])) return false;
    }
    return true;
}

bool valid(const cx_volume_settings& s) {
    if (s.cascade_count < 1 || s.cascade_count > CX_VOLUME_MAX_CASCADES) return false;
    for (int c = 0; c < s.cascade_count; c++) {
        if (s.light_texels[c] < 16 || s.light_texels[c] > 512) return false;
        if (s.light_layers[c] < 4 || s.light_layers[c] > 128) return false;
        if (!std::isfinite(s.light_texel[c]) || !(s.light_texel[c] > 0.0f)) return false;
        if (c > 0 && !(s.light_texel[c] > s.light_texel[c - 1])) return false;
    }
    const float values[] = {s.light_reach,     s.sky_reach,         s.min_light_slope, s.min_step,
                            s.max_step,        s.step_growth,       s.empty_stride,    s.max_step_depth,
                            s.min_transmittance, s.low_stride,      s.local_light_step, s.cheap_light_below,
                            s.local_sky_step,
                            s.lod_footprint,   s.lod_dither,        s.history_weight,  s.far_distance,
                            s.depth_tolerance, s.composite_dither};
    if (!finite_all(values, sizeof(values) / sizeof(values[0]))) return false;
    if (s.light_reach < 0.0f || !(s.sky_reach > 0.0f)) return false;
    if (!(s.min_light_slope > 0.0f) || s.min_light_slope > 1.0f) return false;
    if (s.bake_budget < 1 || s.max_bake_steps < 1 || s.max_bake_steps > 16) return false;
    if (s.divisor < 1 || s.divisor > 4 || s.max_steps < 8 || s.max_steps > 512) return false;
    if (s.interleave != 1 && s.interleave != 2) return false;
    if (!(s.min_step > 0.0f) || s.max_step < s.min_step || !(s.step_growth > 0.0f)) return false;
    if (s.empty_stride < 1.0f || s.low_stride < 1.0f || !(s.max_step_depth > 0.0f)) return false;
    if (s.min_transmittance < 0.0f || s.min_transmittance >= 1.0f) return false;
    if (s.local_light_step < 0.0f || s.local_sky_step < 0.0f || s.lod_footprint < 0.0f) return false;
    if (s.local_quality < 0 || s.local_quality > 2) return false;
    if (s.lod_dither < 0.0f || s.lod_dither > 1.0f) return false;
    if (s.history_weight < 0.0f || s.history_weight > 0.98f) return false;
    if (!(s.far_distance > 0.0f) || !(s.depth_tolerance > 0.0f) || s.composite_dither < 0.0f) return false;
    return true;
}

bool same_layout(const cx_volume_settings& a, const cx_volume_settings& b) {
    if (a.cascade_count != b.cascade_count) return false;
    for (int c = 0; c < a.cascade_count; c++) {
        if (a.light_texels[c] != b.light_texels[c] || a.light_layers[c] != b.light_layers[c]
            || a.light_texel[c] != b.light_texel[c]) {
            return false;
        }
    }
    return true;
}

// Column-major a * b.
void multiply4(const float a[16], const float b[16], float out[16]) {
    for (int col = 0; col < 4; col++) {
        for (int row = 0; row < 4; row++) {
            double sum = 0.0;
            for (int k = 0; k < 4; k++) {
                sum += static_cast<double>(a[k * 4 + row]) * static_cast<double>(b[col * 4 + k]);
            }
            out[col * 4 + row] = static_cast<float>(sum);
        }
    }
}

// A linked program and its uniform locations, looked up once.
struct Program {
    gl::GLuint id = 0;
    std::unordered_map<std::string, gl::GLint> locations;

    gl::GLint at(const char* name) {
        auto found = locations.find(name);
        if (found != locations.end()) return found->second;
        gl::GLint location = gl::api().glGetUniformLocation(id, name);
        locations.emplace(name, location);
        return location;
    }
    void set1i(const char* name, int v) {
        gl::GLint l = at(name);
        if (l >= 0) gl::api().glUniform1i(l, v);
    }
    void set1f(const char* name, float v) {
        gl::GLint l = at(name);
        if (l >= 0) gl::api().glUniform1f(l, v);
    }
    void set2f(const char* name, float x, float y) {
        gl::GLint l = at(name);
        if (l >= 0) gl::api().glUniform2f(l, x, y);
    }
    void set3f(const char* name, float x, float y, float z) {
        gl::GLint l = at(name);
        if (l >= 0) gl::api().glUniform3f(l, x, y, z);
    }
    void set4f(const char* name, float x, float y, float z, float w) {
        gl::GLint l = at(name);
        if (l >= 0) gl::api().glUniform4f(l, x, y, z, w);
    }
    void set3fv(const char* name, int count, const float* v) {
        gl::GLint l = at(name);
        if (l >= 0) gl::api().glUniform3fv(l, count, v);
    }
    void set4fv(const char* name, int count, const float* v) {
        gl::GLint l = at(name);
        if (l >= 0) gl::api().glUniform4fv(l, count, v);
    }
    void setMatrix(const char* name, const float* m) {
        gl::GLint l = at(name);
        if (l >= 0) gl::api().glUniformMatrix4fv(l, 1, gl::FALSE_, m);
    }
    void destroy() {
        if (id != 0) gl::api().glDeleteProgram(id);
        id = 0;
        locations.clear();
    }
};

gl::GLuint make_texture_2d(gl::GLenum internal, gl::GLenum format, gl::GLsizei w, gl::GLsizei h, gl::GLenum filter) {
    const gl::Api& g = gl::api();
    gl::GLuint texture = 0;
    g.glGenTextures(1, &texture);
    g.glBindTexture(gl::TEXTURE_2D, texture);
    g.glTexImage2D(gl::TEXTURE_2D, 0, static_cast<gl::GLint>(internal), w, h, 0, format, gl::FLOAT, nullptr);
    g.glTexParameteri(gl::TEXTURE_2D, gl::TEXTURE_MIN_FILTER, static_cast<gl::GLint>(filter));
    g.glTexParameteri(gl::TEXTURE_2D, gl::TEXTURE_MAG_FILTER, static_cast<gl::GLint>(filter));
    g.glTexParameteri(gl::TEXTURE_2D, gl::TEXTURE_WRAP_S, static_cast<gl::GLint>(gl::CLAMP_TO_EDGE));
    g.glTexParameteri(gl::TEXTURE_2D, gl::TEXTURE_WRAP_T, static_cast<gl::GLint>(gl::CLAMP_TO_EDGE));
    return texture;
}

// A framebuffer over one or two colour textures. Leaves it bound.
gl::GLuint make_framebuffer(gl::GLuint color0, gl::GLuint color1) {
    const gl::Api& g = gl::api();
    gl::GLuint fbo = 0;
    g.glGenFramebuffers(1, &fbo);
    g.glBindFramebuffer(gl::FRAMEBUFFER, fbo);
    g.glFramebufferTexture2D(gl::FRAMEBUFFER, gl::COLOR_ATTACHMENT0, gl::TEXTURE_2D, color0, 0);
    if (color1 != 0) {
        g.glFramebufferTexture2D(gl::FRAMEBUFFER, gl::COLOR_ATTACHMENT1, gl::TEXTURE_2D, color1, 0);
        const gl::GLenum buffers[2] = {gl::COLOR_ATTACHMENT0, gl::COLOR_ATTACHMENT1};
        g.glDrawBuffers(2, buffers);
    }
    if (g.glCheckFramebufferStatus(gl::FRAMEBUFFER) != gl::FRAMEBUFFER_COMPLETE) {
        g.glDeleteFramebuffers(1, &fbo);
        return 0;
    }
    return fbo;
}

// One texture unit's bindings, as the host left them.
struct UnitState {
    int unit = 0;
    gl::GLenum target = gl::TEXTURE_2D;
    gl::GLint texture = 0;
    gl::GLint sampler = 0;

    void save(int u, gl::GLenum t) {
        const gl::Api& g = gl::api();
        unit = u;
        target = t;
        g.glActiveTexture(gl::TEXTURE0 + static_cast<gl::GLenum>(u));
        g.glGetIntegerv(t == gl::TEXTURE_3D ? gl::TEXTURE_BINDING_3D : gl::TEXTURE_BINDING_2D, &texture);
        g.glGetIntegerv(gl::SAMPLER_BINDING, &sampler);
        // A sampler object the host left here would override the pass's own filtering.
        if (sampler != 0) g.glBindSampler(static_cast<gl::GLuint>(u), 0);
    }
    void restore() const {
        const gl::Api& g = gl::api();
        g.glActiveTexture(gl::TEXTURE0 + static_cast<gl::GLenum>(unit));
        g.glBindTexture(target, static_cast<gl::GLuint>(texture));
        if (sampler != 0) g.glBindSampler(static_cast<gl::GLuint>(unit), static_cast<gl::GLuint>(sampler));
    }
};

}  // namespace

struct cx_volume {
    cx_volume_settings settings{};
    FullscreenTriangle quad;
    int variants = 0;
    Program march[CX_VOLUME_MAX_VARIANTS];
    Program light;
    Program temporal;
    Program composite;

    // The light volume: per cascade a 3D texture, and a 2D scratch a layer is baked into before
    // it is copied in (a layer is never rendered to while the volume is sampled).
    gl::GLuint light_texture[CX_VOLUME_MAX_CASCADES] = {0, 0};
    gl::GLuint scratch_texture[CX_VOLUME_MAX_CASCADES] = {0, 0};
    gl::GLuint scratch_fbo[CX_VOLUME_MAX_CASCADES] = {0, 0};
    cx_volume_settings allocated{};  // the layout the textures were allocated for
    bool light_allocated = false;
    bool light_baked = false;        // a whole sweep has run: the volume may be read
    bool light_failed = false;
    vol::LightSchedule schedule;
    int last_bake = 0;
    double light_eye[3] = {0.0, 0.0, 0.0};  // world position of the last bake's eye
    // volume_light.glsl's uniforms as of the last render call.
    float grid[CX_VOLUME_MAX_CASCADES][4] = {{0, 0, 0, 0}, {0, 0, 0, 0}};
    float slab[4] = {0, 1, 1, 0};
    float eye[2] = {0, 0};
    int64_t grid_origin[3] = {0, 0, 0};  // what grid, slab and eye are measured from
    float light_dir[CX_VOLUME_MAX_LIGHTS][3] = {{0, 1, 0}, {0, 1, 0}};
    int light_count = 1;

    // The march's target (the buffer's size, or half of it per axis when interleaved), and the
    // ping-ponged history it is accumulated into: colour, and (distance, visible) beside it.
    gl::GLuint march_fbo = 0;
    gl::GLuint march_color = 0;
    gl::GLuint march_distance = 0;
    gl::GLuint history_fbo[2] = {0, 0};
    gl::GLuint history_color[2] = {0, 0};
    gl::GLuint history_aux[2] = {0, 0};
    gl::GLsizei buffer_width = 0;
    gl::GLsizei buffer_height = 0;
    gl::GLsizei march_width = 0;
    gl::GLsizei march_height = 0;
    int buffer_interleave = 0;
    int history_index = 0;
    bool history_valid = false;
    bool drawn = false;
    int frame = 0;
    float prev_view_proj_rel[16] = {};
    double prev_camera[3] = {0.0, 0.0, 0.0};
    SceneCopy scene;
    gl::GLuint host_depth = 0;  // the host's own depth copy (cx_volume_set_scene); 0 = none

    // Stage timing (cx_volume_profile): five timestamps a frame, in a ring read back later.
    static constexpr int kTimerSlots = 4;
    static constexpr int kTimerMarks = 5;
    bool profile = false;
    gl::GLuint timers[kTimerSlots][kTimerMarks] = {};
    bool timer_issued[kTimerSlots] = {};
    int timer_slot = 0;
    float timings[4] = {0.0f, 0.0f, 0.0f, 0.0f};
};

namespace {

void release_light(cx_volume* v) {
    const gl::Api& g = gl::api();
    for (int c = 0; c < CX_VOLUME_MAX_CASCADES; c++) {
        if (v->light_texture[c] != 0) g.glDeleteTextures(1, &v->light_texture[c]);
        if (v->scratch_texture[c] != 0) g.glDeleteTextures(1, &v->scratch_texture[c]);
        if (v->scratch_fbo[c] != 0) g.glDeleteFramebuffers(1, &v->scratch_fbo[c]);
        v->light_texture[c] = v->scratch_texture[c] = v->scratch_fbo[c] = 0;
    }
    v->light_allocated = false;
    v->light_baked = false;
}

void release_buffers(cx_volume* v) {
    const gl::Api& g = gl::api();
    if (v->march_fbo != 0) g.glDeleteFramebuffers(1, &v->march_fbo);
    if (v->march_color != 0) g.glDeleteTextures(1, &v->march_color);
    if (v->march_distance != 0) g.glDeleteTextures(1, &v->march_distance);
    for (int i = 0; i < 2; i++) {
        if (v->history_fbo[i] != 0) g.glDeleteFramebuffers(1, &v->history_fbo[i]);
        if (v->history_color[i] != 0) g.glDeleteTextures(1, &v->history_color[i]);
        if (v->history_aux[i] != 0) g.glDeleteTextures(1, &v->history_aux[i]);
        v->history_fbo[i] = v->history_color[i] = v->history_aux[i] = 0;
    }
    v->march_fbo = v->march_color = v->march_distance = 0;
    v->buffer_width = v->buffer_height = 0;
    v->march_width = v->march_height = 0;
    v->buffer_interleave = 0;
    v->history_valid = false;
    v->drawn = false;
}

// (Re)allocates the light volume for the current settings: the cascades through the 3D binding
// of unit `unit_3d`, their scratch layers through the 2D binding of `unit_2d` (bindings the
// caller saved and restores). False, with the error set, when it cannot.
bool allocate_light(cx_volume* v, int unit_3d, int unit_2d) {
    const gl::Api& g = gl::api();
    release_light(v);
    const cx_volume_settings& s = v->settings;
    for (int c = 0; c < s.cascade_count; c++) {
        gl::GLsizei n = s.light_texels[c];
        g.glActiveTexture(gl::TEXTURE0 + static_cast<gl::GLenum>(unit_3d));
        g.glGenTextures(1, &v->light_texture[c]);
        g.glBindTexture(gl::TEXTURE_3D, v->light_texture[c]);
        g.glTexImage3D(gl::TEXTURE_3D, 0, static_cast<gl::GLint>(gl::RGBA16F), n, n, s.light_layers[c], 0,
                       gl::RGBA, gl::FLOAT, nullptr);
        g.glTexParameteri(gl::TEXTURE_3D, gl::TEXTURE_MIN_FILTER, static_cast<gl::GLint>(gl::LINEAR));
        g.glTexParameteri(gl::TEXTURE_3D, gl::TEXTURE_MAG_FILTER, static_cast<gl::GLint>(gl::LINEAR));
        // World-anchored texels, addressed modulo the span: x and z wrap, height does not.
        g.glTexParameteri(gl::TEXTURE_3D, gl::TEXTURE_WRAP_S, static_cast<gl::GLint>(gl::REPEAT));
        g.glTexParameteri(gl::TEXTURE_3D, gl::TEXTURE_WRAP_T, static_cast<gl::GLint>(gl::REPEAT));
        g.glTexParameteri(gl::TEXTURE_3D, gl::TEXTURE_WRAP_R, static_cast<gl::GLint>(gl::CLAMP_TO_EDGE));
        g.glActiveTexture(gl::TEXTURE0 + static_cast<gl::GLenum>(unit_2d));
        v->scratch_texture[c] = make_texture_2d(gl::RGBA16F, gl::RGBA, n, n, gl::NEAREST);
        v->scratch_fbo[c] = make_framebuffer(v->scratch_texture[c], 0);
        if (v->scratch_fbo[c] == 0 || g.glGetError() != gl::NO_ERROR_) {
            release_light(v);
            set_error("could not allocate the light volume (cascade " + std::to_string(c) + ", "
                      + std::to_string(n) + "^2 x " + std::to_string(s.light_layers[c]) + ")");
            return false;
        }
    }
    v->allocated = s;
    v->light_allocated = true;
    v->schedule.configure(s.cascade_count, s.light_layers, s.light_texels);
    return true;
}

bool allocate_buffers(cx_volume* v, gl::GLsizei w, gl::GLsizei h, int interleave) {
    release_buffers(v);
    gl::GLsizei mw = (w + interleave - 1) / interleave;
    gl::GLsizei mh = (h + interleave - 1) / interleave;
    v->march_color = make_texture_2d(gl::RGBA16F, gl::RGBA, mw, mh, gl::LINEAR);
    v->march_distance = make_texture_2d(gl::R32F, gl::RED, mw, mh, gl::NEAREST);
    v->march_fbo = make_framebuffer(v->march_color, v->march_distance);
    bool ok = v->march_fbo != 0;
    for (int i = 0; i < 2 && ok; i++) {
        v->history_color[i] = make_texture_2d(gl::RGBA16F, gl::RGBA, w, h, gl::LINEAR);
        v->history_aux[i] = make_texture_2d(gl::RG16F, gl::RG, w, h, gl::NEAREST);
        v->history_fbo[i] = make_framebuffer(v->history_color[i], v->history_aux[i]);
        ok = v->history_fbo[i] != 0;
    }
    if (!ok) {
        release_buffers(v);
        set_error("could not allocate the volumetrics buffers (" + std::to_string(w) + "x" + std::to_string(h) + ")");
        return false;
    }
    v->buffer_width = w;
    v->buffer_height = h;
    v->march_width = mw;
    v->march_height = mh;
    v->buffer_interleave = interleave;
    return true;
}

// Which pixel of each interleave block is marched on frame `frame`: for 2x2, the diagonal first,
// so two frames already cover a checkerboard.
void interleave_offset(int interleave, int frame, int out[2]) {
    static constexpr int kOrder[4][2] = {{0, 0}, {1, 1}, {1, 0}, {0, 1}};
    if (interleave != 2) {
        out[0] = out[1] = 0;
        return;
    }
    out[0] = kOrder[frame & 3][0];
    out[1] = kOrder[frame & 3][1];
}

// This frame's volume_light.glsl values: where the cascades sit in render space.
void update_light_frame(cx_volume* v, const cx_volume_frame& f) {
    const cx_volume_settings& s = v->settings;
    for (int c = 0; c < CX_VOLUME_MAX_CASCADES; c++) {
        int k = c < s.cascade_count ? c : s.cascade_count - 1;
        double span = static_cast<double>(s.light_texels[k]) * static_cast<double>(s.light_texel[k]);
        v->grid[c][0] = vol::grid_offset(f.origin[0], span);
        v->grid[c][1] = vol::grid_offset(f.origin[2], span);
        v->grid[c][2] = static_cast<float>(1.0 / span);
        v->grid[c][3] = static_cast<float>(0.5 * span);
    }
    std::copy(f.origin, f.origin + 3, v->grid_origin);
    v->slab[0] = f.slab_bottom;
    v->slab[1] = f.slab_top;
    v->slab[2] = 1.0f / (f.slab_top - f.slab_bottom);
    v->slab[3] = f.curve;
    v->eye[0] = f.camera[0];
    v->eye[1] = f.camera[2];
    v->light_count = f.light_count;
    for (int i = 0; i < CX_VOLUME_MAX_LIGHTS; i++) {
        vol::limit_slope(f.light_direction[i < f.light_count ? i : 0], s.min_light_slope, v->light_dir[i]);
    }
}

// volume_light.glsl's uniforms on the current program `p`; the cascades are expected on
// units unit0 and unit1. `readable` false tells the shader there is no volume yet. The program's
// coordinates are measured from `origin`: a reader of the next frame may have another than the bake.
void set_light_uniforms(const cx_volume* v, Program& p, int unit0, int unit1, bool readable, const int64_t origin[3]) {
    float shift[3];
    for (int k = 0; k < 3; k++) shift[k] = static_cast<float>(v->grid_origin[k] - origin[k]);
    float grid[CX_VOLUME_MAX_CASCADES][4];
    for (int c = 0; c < CX_VOLUME_MAX_CASCADES; c++) {
        const double span = 2.0 * static_cast<double>(v->grid[c][3]);
        std::copy(v->grid[c], v->grid[c] + 4, grid[c]);
        if (span > 0.0) {
            grid[c][0] = vol::grid_offset(origin[0], span);
            grid[c][1] = vol::grid_offset(origin[2], span);
        }
    }
    p.set1i("uVolLight0", unit0);
    p.set1i("uVolLight1", unit1);
    p.set1i("uVolLightCascades", readable ? v->settings.cascade_count : 0);
    p.set4fv("uVolLightGrid", CX_VOLUME_MAX_CASCADES, &grid[0][0]);
    p.set4f("uVolLightSlab", v->slab[0] + shift[1], v->slab[1] + shift[1], v->slab[2], v->slab[3]);
    p.set2f("uVolLightEye", v->eye[0] + shift[0], v->eye[1] + shift[2]);
    p.set3fv("uVolLightDir", CX_VOLUME_MAX_LIGHTS, &v->light_dir[0][0]);
    p.set1i("uVolLightCount", v->light_count);
}

// Binds the cascades on their units (the far unit takes the near cascade when there is one).
void bind_light_textures(const cx_volume* v, int unit0, int unit1) {
    const gl::Api& g = gl::api();
    g.glActiveTexture(gl::TEXTURE0 + static_cast<gl::GLenum>(unit0));
    g.glBindTexture(gl::TEXTURE_3D, v->light_texture[0]);
    g.glActiveTexture(gl::TEXTURE0 + static_cast<gl::GLenum>(unit1));
    g.glBindTexture(gl::TEXTURE_3D, v->light_texture[v->settings.cascade_count > 1 ? 1 : 0]);
}

// Bakes this frame's share of the light volume. Expects the cascades bound on the frame's 3D
// units and depth test, blending and culling off. Leaves a scratch framebuffer bound.
void bake_light(cx_volume* v, const cx_volume_frame& f) {
    const gl::Api& g = gl::api();
    const cx_volume_settings& s = v->settings;
    double eye_world[3];
    for (int k = 0; k < 3; k++) {
        eye_world[k] = static_cast<double>(f.origin[k]) + static_cast<double>(f.camera[k]);
    }
    bool rebuild = (f.flags & CX_VOLUME_REBUILD_LIGHT) != 0 || !v->light_baked;
    // A cut: most of what the volume holds is another place's.
    double jump = std::hypot(eye_world[0] - v->light_eye[0], eye_world[2] - v->light_eye[2]);
    if (jump > 0.25 * static_cast<double>(s.light_texels[0]) * static_cast<double>(s.light_texel[0])) rebuild = true;
    std::memcpy(v->light_eye, eye_world, sizeof(eye_world));

    int steps[CX_VOLUME_MAX_CASCADES][CX_VOLUME_MAX_LIGHTS] = {{1, 1}, {1, 1}};
    float height = f.slab_top - f.slab_bottom;
    for (int c = 0; c < s.cascade_count; c++) {
        for (int i = 0; i < CX_VOLUME_MAX_LIGHTS; i++) {
            steps[c][i] = vol::bake_steps(height / static_cast<float>(s.light_layers[c]), v->light_dir[i],
                                          s.light_texel[c], s.max_bake_steps);
        }
    }
    std::vector<vol::BakeJob> jobs = v->schedule.plan(v->light_dir, f.light_count, rebuild, s.bake_budget, steps);
    v->last_bake = static_cast<int>(jobs.size());
    if (jobs.empty()) return;

    Program& p = v->light;
    g.glUseProgram(p.id);
    // The bake reads the volume it writes (the layer upstream, and the channels a pass keeps),
    // so it reads it whether or not a whole sweep has run yet.
    set_light_uniforms(v, p, f.units_3d[0], f.units_3d[1], true, f.origin);
    p.set2f("uVolFade", f.fade_start, f.fade_end);
    p.set2f("uVolBakeReach", s.light_reach, s.sky_reach);
    p.set1f("uVolBakeFootprint", s.light_texel[0]);
    int bound = -1;
    for (const vol::BakeJob& job : jobs) {
        int c = job.cascade;
        gl::GLsizei n = s.light_texels[c];
        if (c != bound) {
            g.glBindFramebuffer(gl::FRAMEBUFFER, v->scratch_fbo[c]);
            g.glViewport(0, 0, n, n);
            p.set1i("uVolBakeCascade", c);
            p.set3f("uVolBakeGrid", static_cast<float>(n), static_cast<float>(s.light_layers[c]), s.light_texel[c]);
            gl::GLint at = p.at("uVolBakeSteps");
            if (at >= 0) g.glUniform2i(at, steps[c][0], steps[c][1]);
            g.glActiveTexture(gl::TEXTURE0 + static_cast<gl::GLenum>(f.units_3d[c]));
            bound = c;
        }
        p.set1i("uVolBakeLayer", job.layer);
        p.set3f("uVolBakeMask", job.channel[0] ? 1.0f : 0.0f, job.channel[1] ? 1.0f : 0.0f,
                job.channel[2] ? 1.0f : 0.0f);
        v->quad.draw();
        // The scratch is the read framebuffer too; the active unit holds this cascade.
        g.glCopyTexSubImage3D(gl::TEXTURE_3D, 0, 0, 0, job.layer, 0, 0, n, n);
    }
    v->light_baked = true;
}

// volume_reach.glsl's uniforms, which the march, the temporal stage and the composite must all have alike.
void set_reach_uniforms(Program& p, const cx_volume_frame& f) {
    p.set2f("uVolFade", f.fade_start, f.fade_end);
    p.set2f("uVolDissolve", f.dissolve_start, f.dissolve_end);
}

void march_uniforms(cx_volume* v, Program& p, const cx_volume_frame& f, const float inv_view_proj_rel[16]) {
    const cx_volume_settings& s = v->settings;
    set_light_uniforms(v, p, f.units_3d[0], f.units_3d[1], v->light_baked, f.origin);
    set_reach_uniforms(p, f);
    p.set1i("uVolSceneDepth", f.units_2d[0]);
    p.setMatrix("uVolInvViewProjRel", inv_view_proj_rel);
    p.set3f("uVolCamPos", f.camera[0], f.camera[1], f.camera[2]);
    // A pixel's dither advances once per visit, not once per frame.
    p.set1i("uVolFrame", v->frame / (s.interleave * s.interleave));
    p.set1i("uVolDivisor", s.divisor);
    int offset[2];
    interleave_offset(s.interleave, v->frame, offset);
    gl::GLint at = p.at("uVolInterleave");
    if (at >= 0) gl::api().glUniform3i(at, s.interleave, offset[0], offset[1]);
    p.set2f("uVolBufferSize", static_cast<float>(v->buffer_width), static_cast<float>(v->buffer_height));
    p.set2f("uVolLod", f.lod_medium, f.lod_low);
    p.set4f("uVolStep", s.min_step, s.max_step, s.step_growth, s.empty_stride);
    p.set4f("uVolMarch", s.max_step_depth, s.min_transmittance, s.low_stride, s.local_light_step);
    p.set3f("uVolLodShape", s.lod_footprint, s.lod_dither, s.cheap_light_below);
    p.set2f("uVolLocal", s.local_sky_step, static_cast<float>(s.local_quality));
    p.set1i("uVolMaxSteps", s.max_steps);
}

// Reads back the ring slot about to be reused (issued kTimerSlots frames ago), if it is ready.
void harvest_timers(cx_volume* v) {
    const gl::Api& g = gl::api();
    int slot = v->timer_slot;
    if (!v->timer_issued[slot]) return;
    gl::GLint ready = 0;
    g.glGetQueryObjectiv(v->timers[slot][cx_volume::kTimerMarks - 1], gl::QUERY_RESULT_AVAILABLE, &ready);
    if (ready == 0) return;
    gl::GLuint64 marks[cx_volume::kTimerMarks];
    for (int i = 0; i < cx_volume::kTimerMarks; i++) {
        g.glGetQueryObjectui64v(v->timers[slot][i], gl::QUERY_RESULT, &marks[i]);
    }
    for (int i = 0; i < 4; i++) {
        v->timings[i] = static_cast<float>(static_cast<double>(marks[i + 1] - marks[i]) / 1e6);
    }
    v->timer_issued[slot] = false;
}

void mark_time(cx_volume* v, int mark) {
    // A slot not read back yet (a GPU more than kTimerSlots frames behind) sits this frame out.
    if (v->profile && !v->timer_issued[v->timer_slot]) {
        gl::api().glQueryCounter(v->timers[v->timer_slot][mark], gl::TIMESTAMP);
    }
}

bool valid_frame(const cx_volume* v, const cx_volume_frame& f) {
    if (!(f.slab_top > f.slab_bottom) || !(f.fade_end > f.fade_start) || f.fade_start < 0.0f) {
        set_error("the slab and the fade need bottom < top and 0 <= start < end");
        return false;
    }
    if (!std::isfinite(f.curve) || f.curve < 0.0f) {
        set_error("the slab's curve must be finite and not negative");
        return false;
    }
    if (!std::isfinite(f.dissolve_start) || !std::isfinite(f.dissolve_end)) {
        set_error("the scene's dissolve must be finite");
        return false;
    }
    if (f.light_count < 1 || f.light_count > CX_VOLUME_MAX_LIGHTS) {
        set_error("light_count must be 1.." + std::to_string(CX_VOLUME_MAX_LIGHTS));
        return false;
    }
    if (f.variant < 0 || f.variant >= v->variants) {
        set_error("no such march variant");
        return false;
    }
    const float scalars[] = {f.slab_bottom, f.slab_top, f.fade_start, f.fade_end, f.lod_medium, f.lod_low,
                             f.camera[0],   f.camera[1], f.camera[2]};
    if (!finite_all(scalars, sizeof(scalars) / sizeof(scalars[0])) || !finite_all(f.projection, 16)
        || !finite_all(f.view, 16)) {
        set_error("the frame holds a non-finite value");
        return false;
    }
    for (int i = 0; i < f.light_count; i++) {
        const float* d = f.light_direction[i];
        float length = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        if (!std::isfinite(length) || length < 1e-4f) {
            set_error("a light direction is zero or not finite");
            return false;
        }
    }
    int units[7] = {f.units_2d[0], f.units_2d[1], f.units_2d[2], f.units_2d[3],
                    f.units_2d[4], f.units_3d[0], f.units_3d[1]};
    for (int i = 0; i < 7; i++) {
        if (units[i] < 0 || units[i] > kMaxUnit) {
            set_error("texture units must be 0..79");
            return false;
        }
        for (int j = 0; j < i; j++) {
            if (units[i] == units[j]) {
                set_error("the pass needs seven different texture units");
                return false;
            }
        }
    }
    return true;
}

}  // namespace

extern "C" {

int32_t cx_volume_settings_default(cx_volume_settings* out) {
    clear_error();
    if (out == nullptr) {
        set_error("null settings");
        return CX_ERR_ARG;
    }
    cx_volume_settings s{};
    s.cascade_count = 2;
    s.light_texels[0] = 256;
    s.light_texels[1] = 256;
    s.light_layers[0] = 32;
    s.light_layers[1] = 32;
    s.light_texel[0] = 8.0f;
    s.light_texel[1] = 48.0f;
    s.light_reach = 400.0f;
    s.sky_reach = 12.0f;
    s.min_light_slope = 0.05f;
    s.bake_budget = 300000;
    s.max_bake_steps = 8;
    s.divisor = 2;
    s.interleave = 1;
    s.max_steps = 256;
    s.min_step = 2.0f;
    s.max_step = 40.0f;
    s.step_growth = 0.01f;
    s.empty_stride = 2.0f;
    s.max_step_depth = 0.35f;
    s.min_transmittance = 0.01f;
    s.low_stride = 1.5f;
    s.local_light_step = 3.0f;
    s.cheap_light_below = 0.7f;
    s.local_sky_step = 15.0f;
    s.local_quality = 1;
    s.lod_footprint = 1.5f;
    s.lod_dither = 0.25f;
    s.history_weight = 0.9f;
    s.far_distance = 2000.0f;
    s.depth_tolerance = 0.05f;
    s.composite_dither = 1.0f;
    *out = s;
    return CX_OK;
}

cx_volume* cx_volume_create(const cx_volume_sources* src) {
    clear_error();
    if (src == nullptr || src->fullscreen_vert == nullptr || src->march_frag == nullptr
        || src->light_frag == nullptr || src->temporal_frag == nullptr || src->composite_frag == nullptr
        || src->module == nullptr || src->entry_module == nullptr) {
        set_error("a shader source is missing");
        return nullptr;
    }
    if (src->variant_count < 1 || src->variant_count > CX_VOLUME_MAX_VARIANTS) {
        set_error("variant_count must be 1.." + std::to_string(CX_VOLUME_MAX_VARIANTS));
        return nullptr;
    }
    // Splice first: a missing marker is an error with or without a context.
    std::string error;
    std::string march[CX_VOLUME_MAX_VARIANTS];
    for (int i = 0; i < src->variant_count; i++) {
        march[i] = vol::assemble(src->march_frag, "the march stage", src->variant_defines[i], "// @volume-module",
                                 src->module, error);
        if (march[i].empty()) {
            set_error(error);
            return nullptr;
        }
    }
    std::string light = vol::assemble(src->light_frag, "the light bake stage", src->light_defines,
                                      "// @volume-module", src->module, error);
    std::string temporal = vol::assemble(src->temporal_frag, "the temporal stage", nullptr, "// @volume-entry",
                                         src->entry_module, error);
    std::string composite = vol::assemble(src->composite_frag, "the composite stage", nullptr, "// @volume-entry",
                                          src->entry_module, error);
    if (light.empty() || temporal.empty() || composite.empty()) {
        set_error(error);
        return nullptr;
    }
    if (!require_gl()) return nullptr;
    cx_volume* v = new (std::nothrow) cx_volume();
    if (v == nullptr) {
        set_error("out of memory");
        return nullptr;
    }
    cx_volume_settings_default(&v->settings);
    v->variants = src->variant_count;
    const mason::StateGuard guard("volume create");
    bool ok = v->quad.create();
    for (int i = 0; ok && i < v->variants; i++) {
        v->march[i].id = link_program(src->fullscreen_vert, march[i].c_str(), "volume march");
        ok = v->march[i].id != 0;
    }
    if (ok) ok = (v->light.id = link_program(src->fullscreen_vert, light.c_str(), "volume light bake")) != 0;
    if (ok) ok = (v->temporal.id = link_program(src->fullscreen_vert, temporal.c_str(), "volume temporal")) != 0;
    if (ok) ok = (v->composite.id = link_program(src->fullscreen_vert, composite.c_str(), "volume composite")) != 0;
    if (!ok) {
        std::string kept = last_error();
        cx_volume_destroy(v);
        set_error(kept);
        return nullptr;
    }
    return v;
}

int32_t cx_volume_set_settings(cx_volume* v, const cx_volume_settings* settings) {
    clear_error();
    if (v == nullptr || settings == nullptr) {
        set_error("null volume or settings");
        return CX_ERR_ARG;
    }
    if (!valid(*settings)) {
        set_error("volume settings out of range (see cx_volume_settings in render.h)");
        return CX_ERR_ARG;
    }
    v->settings = *settings;
    v->light_failed = false;
    return CX_OK;
}

int32_t cx_volume_get_settings(const cx_volume* v, cx_volume_settings* out) {
    clear_error();
    if (v == nullptr || out == nullptr) {
        set_error("null volume or output");
        return CX_ERR_ARG;
    }
    *out = v->settings;
    return CX_OK;
}

int32_t cx_volume_programs(const cx_volume* v, uint32_t* out, int32_t capacity) {
    clear_error();
    if (v == nullptr || out == nullptr || capacity < v->variants + 3) {
        set_error("null volume or output, or room for fewer than variant_count + 3 programs");
        return CX_ERR_ARG;
    }
    for (int i = 0; i < v->variants; i++) out[i] = v->march[i].id;
    out[v->variants] = v->light.id;
    out[v->variants + 1] = v->temporal.id;
    out[v->variants + 2] = v->composite.id;
    return v->variants + 3;
}

int32_t cx_volume_render(cx_volume* v, const cx_volume_frame* frame) {
    clear_error();
    if (v == nullptr || frame == nullptr) {
        set_error("null volume or frame");
        return CX_ERR_ARG;
    }
    const cx_volume_frame& f = *frame;
    if (!valid_frame(v, f)) return CX_ERR_ARG;
    // From the eye, not render space's origin: the stages undo it for directions kilometres long, where float would round
    // off a good part of the eye's own height (volRayTo).
    float view_rotation[16];
    std::memcpy(view_rotation, f.view, sizeof(view_rotation));
    view_rotation[12] = view_rotation[13] = view_rotation[14] = 0.0f;
    float view_proj_rel[16];
    float inv_view_proj_rel[16];
    multiply4(f.projection, view_rotation, view_proj_rel);
    if (!invert4(view_proj_rel, inv_view_proj_rel)) {
        set_error("the view-projection matrix is singular");
        return CX_ERR_ARG;
    }
    if (!require_gl()) return CX_ERR_GL;
    const gl::Api& g = gl::api();
    const cx_volume_settings& s = v->settings;
    bool want_light = (f.flags & CX_VOLUME_LIGHT) != 0;
    bool want_draw = (f.flags & CX_VOLUME_DRAW) != 0;
    update_light_frame(v, f);
    if (!want_draw) v->drawn = false;
    if (!want_light && !want_draw) return CX_OK;

    const mason::StateGuard guard("volume");
    // ---- save ----
    gl::GLint draw_fbo = 0, read_fbo = 0, program = 0, vertex_array = 0, active_unit = 0;
    gl::GLint viewport[4] = {0, 0, 0, 0};
    gl::GLint blend_src_rgb = 0, blend_dst_rgb = 0, blend_src_alpha = 0, blend_dst_alpha = 0;
    g.glGetIntegerv(gl::DRAW_FRAMEBUFFER_BINDING, &draw_fbo);
    g.glGetIntegerv(gl::READ_FRAMEBUFFER_BINDING, &read_fbo);
    g.glGetIntegerv(gl::VIEWPORT, viewport);
    g.glGetIntegerv(gl::CURRENT_PROGRAM, &program);
    g.glGetIntegerv(gl::VERTEX_ARRAY_BINDING, &vertex_array);
    g.glGetIntegerv(gl::ACTIVE_TEXTURE, &active_unit);
    g.glGetIntegerv(gl::BLEND_SRC_RGB, &blend_src_rgb);
    g.glGetIntegerv(gl::BLEND_DST_RGB, &blend_dst_rgb);
    g.glGetIntegerv(gl::BLEND_SRC_ALPHA, &blend_src_alpha);
    g.glGetIntegerv(gl::BLEND_DST_ALPHA, &blend_dst_alpha);
    bool depth_test = g.glIsEnabled(gl::DEPTH_TEST) != 0;
    bool blend = g.glIsEnabled(gl::BLEND) != 0;
    bool cull = g.glIsEnabled(gl::CULL_FACE) != 0;
    bool scissor = g.glIsEnabled(gl::SCISSOR_TEST) != 0;
    gl::GLboolean depth_mask = 1;
    g.glGetBooleanv(gl::DEPTH_WRITEMASK, &depth_mask);
    UnitState units[7];
    for (int i = 0; i < 5; i++) units[i].save(f.units_2d[i], gl::TEXTURE_2D);
    for (int i = 0; i < 2; i++) units[5 + i].save(f.units_3d[i], gl::TEXTURE_3D);

    int32_t result = CX_OK;
    g.glDisable(gl::DEPTH_TEST);
    g.glDepthMask(gl::FALSE_);
    g.glDisable(gl::BLEND);
    g.glDisable(gl::CULL_FACE);
    g.glDisable(gl::SCISSOR_TEST);

    if (v->profile) {
        if (v->timers[0][0] == 0) {
            for (auto& slot : v->timers) g.glGenQueries(cx_volume::kTimerMarks, slot);
        }
        harvest_timers(v);
    }
    mark_time(v, 0);

    // ---- the light volume ----
    if (!v->light_failed && (!v->light_allocated || !same_layout(v->allocated, s))) {
        if (!allocate_light(v, f.units_3d[0], f.units_2d[0])) {
            // Draw unshadowed rather than nothing; the error is reported once.
            v->light_failed = true;
            result = CX_ERR_GL;
        }
    }
    if (v->light_allocated) bind_light_textures(v, f.units_3d[0], f.units_3d[1]);
    v->last_bake = 0;
    if (want_light && v->light_allocated) bake_light(v, f);
    mark_time(v, 1);

    if (want_draw) {
        v->drawn = false;
        gl::GLsizei w = viewport[2] / s.divisor > 1 ? viewport[2] / s.divisor : 1;
        gl::GLsizei h = viewport[3] / s.divisor > 1 ? viewport[3] / s.divisor : 1;
        // The scene's depth, on the first 2D unit.
        g.glBindFramebuffer(gl::DRAW_FRAMEBUFFER, static_cast<gl::GLuint>(draw_fbo));
        if (v->host_depth != 0) {
            v->scene.release();
            g.glActiveTexture(gl::TEXTURE0 + static_cast<gl::GLenum>(f.units_2d[0]));
            g.glBindTexture(gl::TEXTURE_2D, v->host_depth);
        } else {
            v->scene.copy_depth(viewport, f.units_2d[0]);
        }
        bool sized = v->march_fbo != 0 && v->buffer_width == w && v->buffer_height == h
                     && v->buffer_interleave == s.interleave;
        if (!sized) {
            g.glActiveTexture(gl::TEXTURE0 + static_cast<gl::GLenum>(f.units_2d[1]));
            sized = allocate_buffers(v, w, h, s.interleave);
            g.glBindTexture(gl::TEXTURE_2D, 0);
        }
        if (!sized) {
            result = CX_ERR_GL;
        } else {
            if ((f.flags & CX_VOLUME_RESET_HISTORY) != 0) v->history_valid = false;

            // Pass 1: the march.
            Program& march = v->march[f.variant];
            g.glBindFramebuffer(gl::FRAMEBUFFER, v->march_fbo);
            g.glViewport(0, 0, v->march_width, v->march_height);
            g.glUseProgram(march.id);
            march_uniforms(v, march, f, inv_view_proj_rel);
            v->quad.draw();
            int offset[2];
            interleave_offset(s.interleave, v->frame, offset);
            v->frame++;
            mark_time(v, 2);

            // Pass 2: blend into the reprojected history. Camera-relative, so a render-origin
            // rebase between frames does not break the reprojection.
            double camera[3];
            float delta[3];
            for (int k = 0; k < 3; k++) {
                camera[k] = static_cast<double>(f.origin[k]) + static_cast<double>(f.camera[k]);
                delta[k] = static_cast<float>(camera[k] - v->prev_camera[k]);
            }
            int resolved = v->history_index;
            int previous = 1 - resolved;
            g.glBindFramebuffer(gl::FRAMEBUFFER, v->history_fbo[resolved]);
            g.glViewport(0, 0, w, h);
            g.glActiveTexture(gl::TEXTURE0 + static_cast<gl::GLenum>(f.units_2d[1]));
            g.glBindTexture(gl::TEXTURE_2D, v->march_color);
            g.glActiveTexture(gl::TEXTURE0 + static_cast<gl::GLenum>(f.units_2d[2]));
            g.glBindTexture(gl::TEXTURE_2D, v->march_distance);
            g.glActiveTexture(gl::TEXTURE0 + static_cast<gl::GLenum>(f.units_2d[3]));
            g.glBindTexture(gl::TEXTURE_2D, v->history_color[previous]);
            g.glActiveTexture(gl::TEXTURE0 + static_cast<gl::GLenum>(f.units_2d[4]));
            g.glBindTexture(gl::TEXTURE_2D, v->history_aux[previous]);
            Program& temporal = v->temporal;
            g.glUseProgram(temporal.id);
            temporal.set1i("uVolSceneDepth", f.units_2d[0]);
            temporal.set1i("uVolCurrent", f.units_2d[1]);
            temporal.set1i("uVolDistance", f.units_2d[2]);
            temporal.set1i("uVolHistory", f.units_2d[3]);
            temporal.set1i("uVolHistoryAux", f.units_2d[4]);
            temporal.set1i("uVolHistoryValid", v->history_valid ? 1 : 0);
            temporal.set1i("uVolDivisor", s.divisor);
            gl::GLint interleave_at = temporal.at("uVolInterleave");
            if (interleave_at >= 0) g.glUniform3i(interleave_at, s.interleave, offset[0], offset[1]);
            temporal.setMatrix("uVolInvViewProjRel", inv_view_proj_rel);
            temporal.set3f("uVolCamPos", f.camera[0], f.camera[1], f.camera[2]);
            temporal.setMatrix("uVolPrevViewProjRel", v->prev_view_proj_rel);
            temporal.set3f("uVolCamDelta", delta[0], delta[1], delta[2]);
            // A pixel marched every Nth frame keeps the same memory in frames, not in visits.
            temporal.set2f("uVolTemporal",
                           std::pow(s.history_weight, static_cast<float>(s.interleave)), s.far_distance);
            temporal.set4f("uVolLightSlab", v->slab[0], v->slab[1], v->slab[2], v->slab[3]);
            set_reach_uniforms(temporal, f);
            v->quad.draw();
            mark_time(v, 3);
            std::memcpy(v->prev_view_proj_rel, view_proj_rel, sizeof(view_proj_rel));
            std::memcpy(v->prev_camera, camera, sizeof(camera));
            v->history_valid = true;
            v->history_index = previous;

            // Pass 3: composite over the scene: scene * transmittance + light.
            g.glBindFramebuffer(gl::FRAMEBUFFER, static_cast<gl::GLuint>(draw_fbo));
            g.glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
            g.glEnable(gl::BLEND);
            g.glBlendFuncSeparate(gl::ONE, gl::SRC_ALPHA, gl::ONE, gl::SRC_ALPHA);
            g.glActiveTexture(gl::TEXTURE0 + static_cast<gl::GLenum>(f.units_2d[1]));
            g.glBindTexture(gl::TEXTURE_2D, v->history_color[resolved]);
            g.glActiveTexture(gl::TEXTURE0 + static_cast<gl::GLenum>(f.units_2d[0]));
            g.glBindTexture(gl::TEXTURE_2D, v->host_depth != 0 ? v->host_depth : v->scene.depth_texture);
            Program& composite = v->composite;
            g.glUseProgram(composite.id);
            composite.set1i("uVolBuffer", f.units_2d[1]);
            composite.set1i("uVolSceneDepth", f.units_2d[0]);
            composite.setMatrix("uVolInvViewProjRel", inv_view_proj_rel);
            composite.set3f("uVolCamPos", f.camera[0], f.camera[1], f.camera[2]);
            composite.set1i("uVolDivisor", s.divisor);
            composite.set2f("uVolComposite", s.depth_tolerance, s.composite_dither);
            composite.set4f("uVolLightSlab", v->slab[0], v->slab[1], v->slab[2], v->slab[3]);
            set_reach_uniforms(composite, f);
            v->quad.draw();
            v->drawn = true;
        }
    }

    if (v->profile) {
        // Every mark is issued every frame (a stage that did not run costs nothing), so a slot
        // always reads back whole.
        if (!want_draw || !v->drawn) {
            mark_time(v, 2);
            mark_time(v, 3);
        }
        mark_time(v, 4);
        v->timer_issued[v->timer_slot] = true;
        v->timer_slot = (v->timer_slot + 1) % cx_volume::kTimerSlots;
    }

    // ---- restore ----
    for (const UnitState& unit : units) unit.restore();
    g.glActiveTexture(static_cast<gl::GLenum>(active_unit));
    g.glBindFramebuffer(gl::DRAW_FRAMEBUFFER, static_cast<gl::GLuint>(draw_fbo));
    g.glBindFramebuffer(gl::READ_FRAMEBUFFER, static_cast<gl::GLuint>(read_fbo));
    g.glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
    g.glUseProgram(static_cast<gl::GLuint>(program));
    g.glBindVertexArray(static_cast<gl::GLuint>(vertex_array));
    g.glBlendFuncSeparate(static_cast<gl::GLenum>(blend_src_rgb), static_cast<gl::GLenum>(blend_dst_rgb),
                          static_cast<gl::GLenum>(blend_src_alpha), static_cast<gl::GLenum>(blend_dst_alpha));
    if (blend) {
        g.glEnable(gl::BLEND);
    } else {
        g.glDisable(gl::BLEND);
    }
    if (depth_test) g.glEnable(gl::DEPTH_TEST);
    if (cull) g.glEnable(gl::CULL_FACE);
    if (scissor) g.glEnable(gl::SCISSOR_TEST);
    g.glDepthMask(depth_mask);
    return result;
}

int32_t cx_volume_light_bind(cx_volume* v, uint32_t program, int32_t first_unit, const int64_t origin[3]) {
    clear_error();
    if (v == nullptr || origin == nullptr || program == 0 || first_unit < 0 || first_unit > kMaxUnit - 1) {
        set_error("null volume or origin, program 0, or a first unit outside 0..78");
        return CX_ERR_ARG;
    }
    if (!require_gl()) return CX_ERR_GL;
    mason::StateGuard guard("volume light bind");
    guard.leaves_unit(first_unit).leaves_unit(first_unit + 1);
    const gl::Api& g = gl::api();
    Program p;
    p.id = program;  // the host's: looked up by name, never deleted here
    bool readable = v->light_allocated && v->light_baked;
    set_light_uniforms(v, p, first_unit, first_unit + 1, readable, origin);
    if (v->light_allocated) {
        gl::GLint active_unit = 0;
        g.glGetIntegerv(gl::ACTIVE_TEXTURE, &active_unit);
        bind_light_textures(v, first_unit, first_unit + 1);
        g.glActiveTexture(static_cast<gl::GLenum>(active_unit));
    }
    return CX_OK;
}

int32_t cx_volume_textures(const cx_volume* v, uint32_t out[4]) {
    clear_error();
    if (v == nullptr || out == nullptr) {
        set_error("null volume or output");
        return CX_ERR_ARG;
    }
    out[0] = v->drawn ? v->history_color[1 - v->history_index] : 0;
    out[1] = v->drawn ? v->history_aux[1 - v->history_index] : 0;
    out[2] = v->light_texture[0];
    out[3] = v->light_texture[1];
    return CX_OK;
}

int64_t cx_volume_gpu_bytes(const cx_volume* v) {
    if (v == nullptr) return 0;
    int64_t bytes = 0;
    if (v->light_allocated) {
        for (int c = 0; c < v->allocated.cascade_count; c++) {
            int64_t n = v->allocated.light_texels[c];
            bytes += n * n * 8 * (static_cast<int64_t>(v->allocated.light_layers[c]) + 1);
        }
    }
    int64_t pixels = static_cast<int64_t>(v->buffer_width) * v->buffer_height;
    bytes += static_cast<int64_t>(v->march_width) * v->march_height * (8 + 4) + 2 * pixels * (8 + 4);
    bytes += static_cast<int64_t>(v->scene.width) * v->scene.height * 4;
    return bytes;
}

int32_t cx_volume_set_scene(cx_volume* v, uint32_t depth) {
    clear_error();
    if (v == nullptr) {
        set_error("null volume");
        return CX_ERR_ARG;
    }
    v->host_depth = depth;
    return CX_OK;
}

int32_t cx_volume_last_bake(const cx_volume* v) { return v != nullptr ? v->last_bake : 0; }

int32_t cx_volume_profile(cx_volume* v, int32_t enable) {
    clear_error();
    if (v == nullptr) {
        set_error("null volume");
        return CX_ERR_ARG;
    }
    v->profile = enable != 0;
    return CX_OK;
}

int32_t cx_volume_timings(const cx_volume* v, float out_ms[4]) {
    clear_error();
    if (v == nullptr || out_ms == nullptr) {
        set_error("null volume or output");
        return CX_ERR_ARG;
    }
    std::memcpy(out_ms, v->timings, sizeof(v->timings));
    return CX_OK;
}

void cx_volume_destroy(cx_volume* v) {
    if (v == nullptr) return;
    if (gl::loaded()) {
        for (Program& p : v->march) p.destroy();
        v->light.destroy();
        v->temporal.destroy();
        v->composite.destroy();
        v->quad.destroy();
        release_light(v);
        release_buffers(v);
        v->scene.release();
        if (v->timers[0][0] != 0) {
            for (auto& slot : v->timers) gl::api().glDeleteQueries(cx_volume::kTimerMarks, slot);
        }
    }
    delete v;
}

}  // extern "C"
