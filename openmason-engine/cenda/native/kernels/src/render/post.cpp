// The post stack (cx_post_*, include/cenda/render.h, OpenMason #127): TAA, bloom, the tone curve and
// grade, screen-space ambient occlusion over the host's ambient capture, and FXAA or SMAA. The final pass
// is cx_tonemap's shader (postfx/tonemap.frag) with the stack's uniforms set; with every effect
// off they are all 0 and the pass draws what cx_tonemap_draw draws.

#include "cenda/render.h"

#include "gl_guard.hpp"
#include "gl_util.hpp"
#include "smaa_textures.hpp"

#include <algorithm>
#include <cmath>
#include <new>
#include <string>
#include <vector>

using namespace cenda;
using namespace cenda::render;

namespace {

constexpr int kMaxBloomLevels = 6;

// The search steps FXAA 3.11 uses at its quality presets 12 / 23 / 39, cut to 5 / 8 / 12.
constexpr float kFxaaSteps[3][12] = {
    {1.0f, 1.5f, 2.0f, 4.0f, 12.0f, 0, 0, 0, 0, 0, 0, 0},
    {1.0f, 1.0f, 1.0f, 1.5f, 2.0f, 2.0f, 4.0f, 8.0f, 0, 0, 0, 0},
    {1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.5f, 2.0f, 2.0f, 2.0f, 2.0f, 4.0f, 8.0f},
};
constexpr int kFxaaStepCount[3] = {5, 8, 12};
constexpr float kFxaaEdgeThreshold[3] = {0.250f, 0.166f, 0.125f};
constexpr float kFxaaEdgeThresholdMin[3] = {0.0833f, 0.0625f, 0.0312f};

constexpr int kAoDirections[3] = {4, 6, 8};
constexpr int kAoSteps[3] = {3, 4, 6};
constexpr int kBloomLevels[3] = {4, 5, 6};

// SMAA's presets by aa_quality (SMAA.hlsl SMAA_PRESET_*).
constexpr const char* kSmaaPresets[3] = {"#define SMAA_PRESET_LOW\n", "#define SMAA_PRESET_MEDIUM\n",
                                         "#define SMAA_PRESET_HIGH\n"};

// TAA's jitter: the first 8 points of the Halton (2, 3) sequence (index 1..8), centred on the pixel.
constexpr int kTaaSequence = 8;

float halton(uint32_t index, uint32_t base) {
    float f = 1.0f;
    float r = 0.0f;
    while (index > 0) {
        f /= static_cast<float>(base);
        r += f * static_cast<float>(index % base);
        index /= base;
    }
    return r;
}

// `source` with `line` inserted after its first line (the #version line).
std::string with_line(const std::string& source, const char* line) {
    size_t eol = source.find('\n');
    if (eol == std::string::npos) return source + "\n" + line;
    return source.substr(0, eol + 1) + line + source.substr(eol + 1);
}

float clampf(float v, float lo, float hi, float fallback) {
    if (!std::isfinite(v)) return fallback;
    return std::min(std::max(v, lo), hi);
}

int32_t clampi(int32_t v, int32_t lo, int32_t hi) { return std::min(std::max(v, lo), hi); }

void sanitize(cx_post_settings& s) {
    s.tonemapper = clampi(s.tonemapper, CX_TONEMAPPER_ACES, CX_TONEMAPPER_AGX);
    s.grade = s.grade != 0 ? 1 : 0;
    for (int i = 0; i < 3; i++) {
        s.lift[i] = clampf(s.lift[i], -1.0f, 1.0f, 0.0f);
        s.gamma[i] = clampf(s.gamma[i], 0.05f, 8.0f, 1.0f);
        s.gain[i] = clampf(s.gain[i], 0.0f, 8.0f, 1.0f);
    }
    s.saturation = clampf(s.saturation, 0.0f, 4.0f, 1.0f);
    s.lut_strength = clampf(s.lut_strength, 0.0f, 1.0f, 1.0f);
    s.bloom = s.bloom != 0 ? 1 : 0;
    s.bloom_quality = clampi(s.bloom_quality, 0, 2);
    s.bloom_threshold = clampf(s.bloom_threshold, 0.0f, 64.0f, 1.0f);
    s.bloom_knee = clampf(s.bloom_knee, 0.0f, 1.0f, 0.5f);
    s.bloom_intensity = clampf(s.bloom_intensity, 0.0f, 4.0f, 0.05f);
    s.bloom_radius = clampf(s.bloom_radius, 0.0f, 1.0f, 0.85f);
    s.bloom_clamp = clampf(s.bloom_clamp, s.bloom_threshold, 65504.0f, 32.0f);
    s.ao = s.ao != 0 ? 1 : 0;
    s.ao_quality = clampi(s.ao_quality, 0, 2);
    s.ao_radius = clampf(s.ao_radius, 0.05f, 16.0f, 1.0f);
    s.ao_strength = clampf(s.ao_strength, 0.0f, 1.0f, 0.8f);
    s.ao_power = clampf(s.ao_power, 0.25f, 8.0f, 1.5f);
    s.ao_bias = clampf(s.ao_bias, 0.0f, 0.5f, 0.1f);
    s.ao_fade_start = clampf(s.ao_fade_start, 0.0f, 1.0e6f, 48.0f);
    s.ao_fade_end = clampf(s.ao_fade_end, s.ao_fade_start, 1.0e6f, 96.0f);
    if (s.ao_fade_end <= s.ao_fade_start) s.ao_fade_end = s.ao_fade_start + 1.0f;
    s.ao_tag_tolerance = clampf(s.ao_tag_tolerance, 0.001f, 0.5f, 0.02f);
    s.aa = clampi(s.aa, CX_AA_NONE, CX_AA_TAA);
    s.aa_quality = clampi(s.aa_quality, 0, 2);
    s.fxaa_subpixel = clampf(s.fxaa_subpixel, 0.0f, 1.0f, 0.75f);
    s.taa_feedback = clampf(s.taa_feedback, 0.0f, 0.98f, 0.9f);
    s.taa_near = clampf(s.taa_near, 0.0f, 64.0f, 0.0f);
}

gl::GLint loc(gl::GLuint program, const char* name) { return gl::api().glGetUniformLocation(program, name); }

void uniform2f(gl::GLuint program, const char* name, float x, float y) {
    gl::GLint at = loc(program, name);
    if (at >= 0) gl::api().glUniform2f(at, x, y);
}

void uniform2i(gl::GLuint program, const char* name, int x, int y) {
    gl::GLint at = loc(program, name);
    if (at >= 0) gl::api().glUniform2i(at, x, y);
}

void uniform4f(gl::GLuint program, const char* name, float x, float y, float z, float w) {
    gl::GLint at = loc(program, name);
    if (at >= 0) gl::api().glUniform4f(at, x, y, z, w);
}

void uniform1fv(gl::GLuint program, const char* name, int count, const float* v) {
    gl::GLint at = loc(program, name);
    if (at >= 0) gl::api().glUniform1fv(at, count, v);
}

void uniform_matrix4(gl::GLuint program, const char* name, const float* m) {
    gl::GLint at = loc(program, name);
    if (at >= 0) gl::api().glUniformMatrix4fv(at, 1, gl::FALSE_, m);
}

// A texture for a lookup table: `w` x `h` of `format` (RG8 / R8) from tightly packed rows, linear, clamped.
gl::GLuint upload_lookup(gl::GLsizei w, gl::GLsizei h, gl::GLenum internal_format, gl::GLenum format,
                         const unsigned char* bytes) {
    const gl::Api& g = gl::api();
    gl::GLint active = 0, bound = 0, alignment = 4;
    g.glGetIntegerv(gl::ACTIVE_TEXTURE, &active);
    g.glActiveTexture(gl::TEXTURE0);
    g.glGetIntegerv(gl::TEXTURE_BINDING_2D, &bound);
    g.glGetIntegerv(gl::UNPACK_ALIGNMENT, &alignment);
    g.glPixelStorei(gl::UNPACK_ALIGNMENT, 1);
    gl::GLuint texture = 0;
    g.glGenTextures(1, &texture);
    g.glBindTexture(gl::TEXTURE_2D, texture);
    g.glTexImage2D(gl::TEXTURE_2D, 0, static_cast<gl::GLint>(internal_format), w, h, 0, format, gl::UNSIGNED_BYTE,
                   bytes);
    g.glTexParameteri(gl::TEXTURE_2D, gl::TEXTURE_MIN_FILTER, static_cast<gl::GLint>(gl::LINEAR));
    g.glTexParameteri(gl::TEXTURE_2D, gl::TEXTURE_MAG_FILTER, static_cast<gl::GLint>(gl::LINEAR));
    g.glTexParameteri(gl::TEXTURE_2D, gl::TEXTURE_WRAP_S, static_cast<gl::GLint>(gl::CLAMP_TO_EDGE));
    g.glTexParameteri(gl::TEXTURE_2D, gl::TEXTURE_WRAP_T, static_cast<gl::GLint>(gl::CLAMP_TO_EDGE));
    g.glPixelStorei(gl::UNPACK_ALIGNMENT, alignment);
    g.glBindTexture(gl::TEXTURE_2D, static_cast<gl::GLuint>(bound));
    g.glActiveTexture(static_cast<gl::GLenum>(active));
    return texture;
}

// One texture unit's 2D binding (and sampler object) as the host left it.
struct UnitState {
    int unit = 0;
    gl::GLint texture = 0;
    gl::GLint sampler = 0;

    void save(int u) {
        const gl::Api& g = gl::api();
        unit = u;
        g.glActiveTexture(gl::TEXTURE0 + static_cast<gl::GLenum>(u));
        g.glGetIntegerv(gl::TEXTURE_BINDING_2D, &texture);
        g.glGetIntegerv(gl::SAMPLER_BINDING, &sampler);
        // A sampler object the host left here would override the pass's own filtering.
        if (sampler != 0) g.glBindSampler(static_cast<gl::GLuint>(u), 0);
    }
    void restore() const {
        const gl::Api& g = gl::api();
        g.glActiveTexture(gl::TEXTURE0 + static_cast<gl::GLenum>(unit));
        g.glBindTexture(gl::TEXTURE_2D, static_cast<gl::GLuint>(texture));
        if (sampler != 0) g.glBindSampler(static_cast<gl::GLuint>(unit), static_cast<gl::GLuint>(sampler));
    }
};

// The blend function and equation as the host left them.
struct BlendState {
    gl::GLint src_rgb = 0, dst_rgb = 0, src_alpha = 0, dst_alpha = 0, eq_rgb = 0, eq_alpha = 0;

    void save() {
        const gl::Api& g = gl::api();
        g.glGetIntegerv(gl::BLEND_SRC_RGB, &src_rgb);
        g.glGetIntegerv(gl::BLEND_DST_RGB, &dst_rgb);
        g.glGetIntegerv(gl::BLEND_SRC_ALPHA, &src_alpha);
        g.glGetIntegerv(gl::BLEND_DST_ALPHA, &dst_alpha);
        g.glGetIntegerv(gl::BLEND_EQUATION_RGB, &eq_rgb);
        g.glGetIntegerv(gl::BLEND_EQUATION_ALPHA, &eq_alpha);
    }
    void restore() const {
        const gl::Api& g = gl::api();
        g.glBlendFuncSeparate(static_cast<gl::GLenum>(src_rgb), static_cast<gl::GLenum>(dst_rgb),
                              static_cast<gl::GLenum>(src_alpha), static_cast<gl::GLenum>(dst_alpha));
        g.glBlendEquationSeparate(static_cast<gl::GLenum>(eq_rgb), static_cast<gl::GLenum>(eq_alpha));
    }
};

// Everything a mid-frame pass changes, put back as the host left it.
struct SavedState {
    gl::GLint draw_fbo = 0, read_fbo = 0, program = 0, vertex_array = 0, active_unit = 0;
    gl::GLint viewport[4] = {0, 0, 0, 0};
    BlendState blending;
    bool depth_test = false, blend = false, cull = false, scissor = false;
    gl::GLboolean depth_mask = 1;
    gl::GLboolean color_mask[4] = {1, 1, 1, 1};
    UnitState units[3];

    void save() {
        const gl::Api& g = gl::api();
        g.glGetIntegerv(gl::DRAW_FRAMEBUFFER_BINDING, &draw_fbo);
        g.glGetIntegerv(gl::READ_FRAMEBUFFER_BINDING, &read_fbo);
        g.glGetIntegerv(gl::VIEWPORT, viewport);
        g.glGetIntegerv(gl::CURRENT_PROGRAM, &program);
        g.glGetIntegerv(gl::VERTEX_ARRAY_BINDING, &vertex_array);
        g.glGetIntegerv(gl::ACTIVE_TEXTURE, &active_unit);
        blending.save();
        depth_test = g.glIsEnabled(gl::DEPTH_TEST) != 0;
        blend = g.glIsEnabled(gl::BLEND) != 0;
        cull = g.glIsEnabled(gl::CULL_FACE) != 0;
        scissor = g.glIsEnabled(gl::SCISSOR_TEST) != 0;
        g.glGetBooleanv(gl::DEPTH_WRITEMASK, &depth_mask);
        g.glGetBooleanv(gl::COLOR_WRITEMASK, color_mask);
        for (int i = 0; i < 3; i++) units[i].save(i);
    }

    void restore() const {
        const gl::Api& g = gl::api();
        for (const UnitState& unit : units) unit.restore();
        g.glActiveTexture(static_cast<gl::GLenum>(active_unit));
        g.glBindFramebuffer(gl::DRAW_FRAMEBUFFER, static_cast<gl::GLuint>(draw_fbo));
        g.glBindFramebuffer(gl::READ_FRAMEBUFFER, static_cast<gl::GLuint>(read_fbo));
        g.glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
        g.glUseProgram(static_cast<gl::GLuint>(program));
        g.glBindVertexArray(static_cast<gl::GLuint>(vertex_array));
        blending.restore();
        if (blend) {
            g.glEnable(gl::BLEND);
        } else {
            g.glDisable(gl::BLEND);
        }
        if (depth_test) {
            g.glEnable(gl::DEPTH_TEST);
        } else {
            g.glDisable(gl::DEPTH_TEST);
        }
        if (cull) {
            g.glEnable(gl::CULL_FACE);
        } else {
            g.glDisable(gl::CULL_FACE);
        }
        if (scissor) {
            g.glEnable(gl::SCISSOR_TEST);
        } else {
            g.glDisable(gl::SCISSOR_TEST);
        }
        g.glDepthMask(depth_mask);
        g.glColorMask(color_mask[0], color_mask[1], color_mask[2], color_mask[3]);
    }
};

// Binds `fbo` for drawing and reading, remembering what was bound; restore() puts both back.
struct FboScope {
    gl::GLint draw = 0, read = 0;
    explicit FboScope(gl::GLuint fbo) {
        const gl::Api& g = gl::api();
        g.glGetIntegerv(gl::DRAW_FRAMEBUFFER_BINDING, &draw);
        g.glGetIntegerv(gl::READ_FRAMEBUFFER_BINDING, &read);
        g.glBindFramebuffer(gl::FRAMEBUFFER, fbo);
    }
    ~FboScope() {
        const gl::Api& g = gl::api();
        g.glBindFramebuffer(gl::DRAW_FRAMEBUFFER, static_cast<gl::GLuint>(draw));
        g.glBindFramebuffer(gl::READ_FRAMEBUFFER, static_cast<gl::GLuint>(read));
    }
};

void bind_texture(int unit, gl::GLuint texture) {
    const gl::Api& g = gl::api();
    g.glActiveTexture(gl::TEXTURE0 + static_cast<gl::GLenum>(unit));
    g.glBindTexture(gl::TEXTURE_2D, texture);
}

// (Re)creates `target` at w x h unless it already is that size.
bool ensure_target(ColorTarget& target, gl::GLsizei w, gl::GLsizei h, gl::GLenum format) {
    if (target.fbo != 0 && target.width == w && target.height == h) return true;
    target.destroy();
    return target.create(w, h, format);
}

}  // namespace

struct cx_post {
    cx_post_settings settings{};
    FullscreenTriangle quad;
    gl::GLuint tonemap = 0, bloom_down = 0, bloom_up = 0, ao = 0, ao_blur = 0, ao_apply = 0, fxaa = 0;

    ColorTarget bloom_levels[kMaxBloomLevels];
    int bloom_count = 0;

    ColorTarget ao_a, ao_b;  // half resolution, r visibility, g view distance
    gl::GLuint ao_fbo = 0;   // draws into the host's scene colour

    // The ambient capture: the host's framebuffer and the attachment the stack gives it.
    gl::GLuint ambient_fbo = 0;
    gl::GLsizei ambient_width = 0, ambient_height = 0;
    gl::GLuint ambient_texture = 0;
    gl::GLsizei ambient_texture_width = 0, ambient_texture_height = 0;
    gl::GLuint ambient_attached_to = 0;

    ColorTarget ldr;  // the tone-mapped frame for FXAA (RGBA8, luma in alpha) and SMAA

    gl::GLuint lut_texture = 0;
    int lut_size = 0;

    // SMAA: programs per preset (linked on first use), its lookup textures and targets.
    std::string smaa_sources[6];  // edge vert/frag, weight vert/frag, blend vert/frag
    gl::GLuint smaa_edge[3] = {0, 0, 0}, smaa_weight[3] = {0, 0, 0}, smaa_blend[3] = {0, 0, 0};
    gl::GLuint smaa_area = 0, smaa_search = 0;
    ColorTarget smaa_edges, smaa_weights;  // RG8, RGBA8

    // TAA: the resolve program, two histories (ping-pong), the jitter sequence's position.
    gl::GLuint taa = 0;
    ColorTarget taa_history[2];  // RGBA16F
    int taa_latest = 0;          // the history last written
    bool taa_valid = false;
    uint32_t taa_index = 0;
};

namespace {

void release(cx_post* p) {
    if (!gl::loaded()) return;
    const gl::Api& g = gl::api();
    for (gl::GLuint program : {p->tonemap, p->bloom_down, p->bloom_up, p->ao, p->ao_blur, p->ao_apply, p->fxaa,
                               p->taa}) {
        if (program != 0) g.glDeleteProgram(program);
    }
    for (int q = 0; q < 3; q++) {
        for (gl::GLuint program : {p->smaa_edge[q], p->smaa_weight[q], p->smaa_blend[q]}) {
            if (program != 0) g.glDeleteProgram(program);
        }
    }
    for (gl::GLuint* texture : {&p->smaa_area, &p->smaa_search}) {
        if (*texture != 0) g.glDeleteTextures(1, texture);
        *texture = 0;
    }
    p->smaa_edges.destroy();
    p->smaa_weights.destroy();
    p->taa_history[0].destroy();
    p->taa_history[1].destroy();
    for (ColorTarget& level : p->bloom_levels) level.destroy();
    p->ao_a.destroy();
    p->ao_b.destroy();
    p->ldr.destroy();
    if (p->ao_fbo != 0) g.glDeleteFramebuffers(1, &p->ao_fbo);
    if (p->ambient_texture != 0) g.glDeleteTextures(1, &p->ambient_texture);
    if (p->lut_texture != 0) g.glDeleteTextures(1, &p->lut_texture);
    p->quad.destroy();
}

// Sets each program's samplers to their units, once.
void bind_samplers(cx_post* p) {
    const gl::Api& g = gl::api();
    struct Binding {
        gl::GLuint program;
        const char* name;
        int unit;
    };
    const Binding bindings[] = {
        {p->tonemap, "sceneColor", 0},  {p->tonemap, "bloomTexture", 1},  {p->tonemap, "gradeLut", 2},
        {p->bloom_down, "source", 0},   {p->bloom_up, "source", 0},       {p->ao, "depthTexture", 0},
        {p->ao_blur, "source", 0},      {p->ao_apply, "aoTexture", 0},    {p->ao_apply, "ambientTexture", 1},
        {p->ao_apply, "depthTexture", 2}, {p->fxaa, "source", 0},
        {p->taa, "sceneColor", 0},      {p->taa, "history", 1},           {p->taa, "sceneDepth", 2},
    };
    gl::GLint previous = 0;
    g.glGetIntegerv(gl::CURRENT_PROGRAM, &previous);
    for (const Binding& b : bindings) {
        g.glUseProgram(b.program);
        uniform1i(b.program, b.name, b.unit);
    }
    g.glUseProgram(static_cast<gl::GLuint>(previous));
}

// Allocates (or resizes) the capture attachment and attaches it to the host's framebuffer.
bool ensure_ambient(cx_post* p) {
    if (p->ambient_fbo == 0 || p->ambient_width <= 0 || p->ambient_height <= 0) return false;
    const gl::Api& g = gl::api();
    bool reallocate = p->ambient_texture == 0 || p->ambient_texture_width != p->ambient_width
                      || p->ambient_texture_height != p->ambient_height;
    if (reallocate) {
        gl::GLint active = 0, bound = 0;
        g.glGetIntegerv(gl::ACTIVE_TEXTURE, &active);
        g.glActiveTexture(gl::TEXTURE0);
        g.glGetIntegerv(gl::TEXTURE_BINDING_2D, &bound);
        if (p->ambient_texture == 0) g.glGenTextures(1, &p->ambient_texture);
        g.glBindTexture(gl::TEXTURE_2D, p->ambient_texture);
        g.glTexImage2D(gl::TEXTURE_2D, 0, static_cast<gl::GLint>(gl::RGBA16F), p->ambient_width, p->ambient_height, 0,
                       gl::RGBA, gl::FLOAT, nullptr);
        g.glTexParameteri(gl::TEXTURE_2D, gl::TEXTURE_MIN_FILTER, static_cast<gl::GLint>(gl::NEAREST));
        g.glTexParameteri(gl::TEXTURE_2D, gl::TEXTURE_MAG_FILTER, static_cast<gl::GLint>(gl::NEAREST));
        g.glTexParameteri(gl::TEXTURE_2D, gl::TEXTURE_WRAP_S, static_cast<gl::GLint>(gl::CLAMP_TO_EDGE));
        g.glTexParameteri(gl::TEXTURE_2D, gl::TEXTURE_WRAP_T, static_cast<gl::GLint>(gl::CLAMP_TO_EDGE));
        g.glBindTexture(gl::TEXTURE_2D, static_cast<gl::GLuint>(bound));
        g.glActiveTexture(static_cast<gl::GLenum>(active));
        p->ambient_texture_width = p->ambient_width;
        p->ambient_texture_height = p->ambient_height;
        p->ambient_attached_to = 0;
    }
    if (p->ambient_attached_to != p->ambient_fbo) {
        FboScope scope(p->ambient_fbo);
        g.glFramebufferTexture2D(gl::FRAMEBUFFER, gl::COLOR_ATTACHMENT1, gl::TEXTURE_2D, p->ambient_texture, 0);
        const gl::GLenum buffers[2] = {gl::COLOR_ATTACHMENT0, gl::NONE};
        g.glDrawBuffers(2, buffers);
        gl::GLenum status = g.glCheckFramebufferStatus(gl::FRAMEBUFFER);
        if (status != gl::FRAMEBUFFER_COMPLETE) {
            g.glFramebufferTexture2D(gl::FRAMEBUFFER, gl::COLOR_ATTACHMENT1, gl::TEXTURE_2D, 0, 0);
            set_error("the scene framebuffer is incomplete with the ambient attachment (status "
                      + std::to_string(status) + ")");
            return false;
        }
        p->ambient_attached_to = p->ambient_fbo;
    }
    return true;
}

bool ambient_ready(const cx_post* p, uint32_t fbo) {
    return p->settings.ao != 0 && p->ambient_texture != 0 && p->ambient_attached_to == fbo
           && p->ambient_texture_width == p->ambient_width && p->ambient_texture_height == p->ambient_height;
}

// Bloom into bloom_levels[0] (half resolution); returns the level count drawn, 0 when off.
int draw_bloom(cx_post* p, const cx_post_frame& f, gl::GLuint source) {
    const cx_post_settings& s = p->settings;
    if (s.bloom == 0 || s.bloom_intensity <= 0.0f) return 0;
    const gl::Api& g = gl::api();
    int wanted = kBloomLevels[s.bloom_quality];
    int count = 0;
    gl::GLsizei w = std::max(1, (f.width + 1) / 2);
    gl::GLsizei h = std::max(1, (f.height + 1) / 2);
    for (int i = 0; i < wanted; i++) {
        if (i > 0 && (w < 2 || h < 2)) break;
        if (!ensure_target(p->bloom_levels[i], w, h, gl::R11F_G11F_B10F)) return -1;
        count++;
        w = std::max(1, w / 2);
        h = std::max(1, h / 2);
    }
    for (int i = count; i < kMaxBloomLevels; i++) p->bloom_levels[i].destroy();
    p->bloom_count = count;
    bool wide = s.bloom_quality > 0;

    g.glDisable(gl::BLEND);
    g.glUseProgram(p->bloom_down);
    uniform1i(p->bloom_down, "wideFilter", wide ? 1 : 0);
    float knee = std::max(s.bloom_threshold * s.bloom_knee, 1e-5f);
    uniform4f(p->bloom_down, "threshold", s.bloom_threshold, s.bloom_threshold - knee, 2.0f * knee, 0.25f / knee);
    uniform1f(p->bloom_down, "exposure", f.exposure);
    uniform1f(p->bloom_down, "clampValue", s.bloom_clamp);
    for (int i = 0; i < count; i++) {
        p->bloom_levels[i].bind();
        if (i == 0) {
            bind_texture(0, source);
            uniform2f(p->bloom_down, "sourceTexel", 1.0f / static_cast<float>(f.width),
                      1.0f / static_cast<float>(f.height));
        } else {
            bind_texture(0, p->bloom_levels[i - 1].texture);
            uniform2f(p->bloom_down, "sourceTexel", 1.0f / static_cast<float>(p->bloom_levels[i - 1].width),
                      1.0f / static_cast<float>(p->bloom_levels[i - 1].height));
        }
        uniform1i(p->bloom_down, "prefilter", i == 0 ? 1 : 0);
        p->quad.draw();
    }

    BlendState host;
    host.save();
    g.glEnable(gl::BLEND);
    g.glBlendEquationSeparate(gl::FUNC_ADD, gl::FUNC_ADD);
    g.glBlendFuncSeparate(gl::ONE, gl::ONE, gl::ONE, gl::ONE);
    g.glUseProgram(p->bloom_up);
    uniform1i(p->bloom_up, "wideFilter", wide ? 1 : 0);
    uniform1f(p->bloom_up, "radius", std::max(s.bloom_radius, 0.05f));
    for (int i = count - 1; i >= 1; i--) {
        p->bloom_levels[i - 1].bind();
        bind_texture(0, p->bloom_levels[i].texture);
        uniform2f(p->bloom_up, "sourceTexel", 1.0f / static_cast<float>(p->bloom_levels[i].width),
                  1.0f / static_cast<float>(p->bloom_levels[i].height));
        p->quad.draw();
    }
    g.glDisable(gl::BLEND);
    host.restore();
    return count;
}

// Links SMAA's three programs at preset `q` unless they are linked; false (cx_last_error set) on failure.
bool ensure_smaa(cx_post* p, int q) {
    if (p->smaa_edge[q] != 0 && p->smaa_weight[q] != 0 && p->smaa_blend[q] != 0) return true;
    const char* preset = kSmaaPresets[q];
    struct Pass {
        gl::GLuint* slot;
        int vert, frag;
        const char* label;
    };
    const Pass passes[] = {{&p->smaa_edge[q], 0, 1, "post smaa edge"},
                           {&p->smaa_weight[q], 2, 3, "post smaa weight"},
                           {&p->smaa_blend[q], 4, 5, "post smaa blend"}};
    const gl::Api& g = gl::api();
    gl::GLint previous = 0;
    g.glGetIntegerv(gl::CURRENT_PROGRAM, &previous);
    for (const Pass& pass : passes) {
        if (*pass.slot != 0) continue;
        std::string vert = with_line(p->smaa_sources[pass.vert], preset);
        std::string frag = with_line(p->smaa_sources[pass.frag], preset);
        *pass.slot = link_program(vert.c_str(), frag.c_str(), pass.label);
        if (*pass.slot == 0) {
            g.glUseProgram(static_cast<gl::GLuint>(previous));
            return false;
        }
    }
    g.glUseProgram(p->smaa_edge[q]);
    uniform1i(p->smaa_edge[q], "colorTex", 0);
    g.glUseProgram(p->smaa_weight[q]);
    uniform1i(p->smaa_weight[q], "edgesTex", 0);
    uniform1i(p->smaa_weight[q], "areaTex", 1);
    uniform1i(p->smaa_weight[q], "searchTex", 2);
    g.glUseProgram(p->smaa_blend[q]);
    uniform1i(p->smaa_blend[q], "colorTex", 0);
    uniform1i(p->smaa_blend[q], "blendTex", 1);
    g.glUseProgram(static_cast<gl::GLuint>(previous));
    return true;
}

void jitter_for(const cx_post* p, int32_t width, int32_t height, float out[2]) {
    uint32_t n = p->taa_index % kTaaSequence + 1;
    out[0] = 2.0f * (halton(n, 2) - 0.5f) / static_cast<float>(width);
    out[1] = 2.0f * (halton(n, 3) - 0.5f) / static_cast<float>(height);
}

// The TAA resolve into the next history; returns the texture the rest of the stack reads (the
// scene colour when TAA is off or failed).
gl::GLuint resolve_taa(cx_post* p, const cx_post_frame& f, int32_t& result) {
    const cx_post_settings& s = p->settings;
    if (s.aa != CX_AA_TAA) {
        if (p->taa_history[0].fbo != 0 || p->taa_history[1].fbo != 0) {
            p->taa_history[0].destroy();
            p->taa_history[1].destroy();
        }
        p->taa_valid = false;
        return f.scene_color;
    }
    for (ColorTarget& h : p->taa_history) {
        if (h.fbo == 0 || h.width != f.width || h.height != f.height) {
            p->taa_valid = false;
            if (!ensure_target(h, f.width, f.height, gl::RGBA16F)) {
                result = CX_ERR_GL;
                p->taa_history[0].destroy();
                p->taa_history[1].destroy();
                return f.scene_color;
            }
        }
    }
    if (f.reset != 0 || f.scene_depth == 0) p->taa_valid = false;
    const gl::Api& g = gl::api();
    int next = 1 - p->taa_latest;
    float jitter[2];
    jitter_for(p, f.width, f.height, jitter);
    p->taa_history[next].bind();
    g.glUseProgram(p->taa);
    bind_texture(2, f.scene_depth);
    bind_texture(1, p->taa_history[p->taa_latest].texture);
    bind_texture(0, f.scene_color);
    uniform2f(p->taa, "texel", 1.0f / static_cast<float>(f.width), 1.0f / static_cast<float>(f.height));
    uniform2f(p->taa, "jitterNdc", jitter[0], jitter[1]);
    uniform_matrix4(p->taa, "reprojection", f.reprojection);
    uniform1f(p->taa, "feedback", s.taa_feedback);
    uniform1i(p->taa, "historyValid", p->taa_valid && f.scene_depth != 0 ? 1 : 0);
    uniform1i(p->taa, "catmullRom", s.aa_quality > 0 ? 1 : 0);
    uniform2f(p->taa, "depthParams", f.projection[10], f.projection[14]);
    uniform1f(p->taa, "nearDistance", f.scene_depth != 0 && f.projection[14] != 0.0f ? s.taa_near : 0.0f);
    p->quad.draw();
    p->taa_latest = next;
    p->taa_valid = true;
    return p->taa_history[next].texture;
}

}  // namespace

extern "C" {

int32_t cx_post_defaults(cx_post_settings* out) {
    clear_error();
    if (out == nullptr) {
        set_error("null settings");
        return CX_ERR_ARG;
    }
    cx_post_settings s{};
    s.tonemapper = CX_TONEMAPPER_ACES;
    s.grade = 0;
    for (int i = 0; i < 3; i++) {
        s.lift[i] = 0.0f;
        s.gamma[i] = 1.0f;
        s.gain[i] = 1.0f;
    }
    s.saturation = 1.0f;
    s.lut_strength = 1.0f;
    s.bloom = 0;
    s.bloom_quality = 1;
    s.bloom_threshold = 1.0f;
    s.bloom_knee = 0.5f;
    s.bloom_intensity = 0.05f;
    s.bloom_radius = 0.85f;
    s.bloom_clamp = 32.0f;
    s.ao = 0;
    s.ao_quality = 1;
    s.ao_radius = 1.0f;
    s.ao_strength = 0.8f;
    s.ao_power = 1.5f;
    s.ao_bias = 0.1f;
    s.ao_fade_start = 48.0f;
    s.ao_fade_end = 96.0f;
    s.ao_tag_tolerance = 0.02f;
    s.aa = CX_AA_NONE;
    s.aa_quality = 1;
    s.fxaa_subpixel = 0.75f;
    s.taa_feedback = 0.9f;
    s.taa_near = 0.0f;
    *out = s;
    return CX_OK;
}

cx_post* cx_post_create(const cx_post_sources* src) {
    clear_error();
    if (src == nullptr || src->vertex == nullptr || src->tonemap == nullptr || src->bloom_down == nullptr
        || src->bloom_up == nullptr || src->ao == nullptr || src->ao_blur == nullptr || src->ao_apply == nullptr
        || src->fxaa == nullptr || src->smaa_edge_vert == nullptr || src->smaa_edge_frag == nullptr
        || src->smaa_weight_vert == nullptr || src->smaa_weight_frag == nullptr || src->smaa_blend_vert == nullptr
        || src->smaa_blend_frag == nullptr || src->taa == nullptr) {
        set_error("a shader source is missing");
        return nullptr;
    }
    if (!require_gl()) return nullptr;
    cx_post* p = new (std::nothrow) cx_post();
    if (p == nullptr) {
        set_error("out of memory");
        return nullptr;
    }
    cx_post_defaults(&p->settings);
    const mason::StateGuard guard("post create");
    if (!p->quad.create()) {
        delete p;
        return nullptr;
    }
    struct Stage {
        gl::GLuint* slot;
        const char* source;
        const char* label;
    };
    const Stage stages[] = {
        {&p->tonemap, src->tonemap, "post tonemap"},   {&p->bloom_down, src->bloom_down, "post bloom_down"},
        {&p->bloom_up, src->bloom_up, "post bloom_up"}, {&p->ao, src->ao, "post ao"},
        {&p->ao_blur, src->ao_blur, "post ao_blur"},    {&p->ao_apply, src->ao_apply, "post ao_apply"},
        {&p->fxaa, src->fxaa, "post fxaa"},           {&p->taa, src->taa, "post taa"},
    };
    for (const Stage& stage : stages) {
        *stage.slot = link_program(src->vertex, stage.source, stage.label);
        if (*stage.slot == 0) {
            release(p);
            delete p;
            return nullptr;
        }
    }
    bind_samplers(p);
    const char* smaa[6] = {src->smaa_edge_vert,   src->smaa_edge_frag,  src->smaa_weight_vert,
                           src->smaa_weight_frag, src->smaa_blend_vert, src->smaa_blend_frag};
    for (int i = 0; i < 6; i++) p->smaa_sources[i] = smaa[i];
    p->smaa_area = upload_lookup(smaa::kAreaWidth, smaa::kAreaHeight, gl::RG8, gl::RG, smaa::area_bytes());
    p->smaa_search = upload_lookup(smaa::kSearchWidth, smaa::kSearchHeight, gl::R8, gl::RED, smaa::search_bytes());
    if (p->smaa_area == 0 || p->smaa_search == 0) {
        set_error("could not upload SMAA's lookup textures");
        release(p);
        delete p;
        return nullptr;
    }
    return p;
}

int32_t cx_post_set_settings(cx_post* p, const cx_post_settings* settings) {
    clear_error();
    if (p == nullptr || settings == nullptr) {
        set_error("null post stack or settings");
        return CX_ERR_ARG;
    }
    cx_post_settings s = *settings;
    sanitize(s);
    p->settings = s;
    return CX_OK;
}

int32_t cx_post_get_settings(const cx_post* p, cx_post_settings* out) {
    clear_error();
    if (p == nullptr || out == nullptr) {
        set_error("null post stack or settings");
        return CX_ERR_ARG;
    }
    *out = p->settings;
    return CX_OK;
}

int32_t cx_post_set_lut(cx_post* p, const uint8_t* rgba, int32_t size) {
    clear_error();
    if (p == nullptr) {
        set_error("null post stack");
        return CX_ERR_ARG;
    }
    if (rgba == nullptr || size == 0) {
        if (p->lut_texture != 0) {
            if (!require_gl()) return CX_ERR_GL;
            gl::api().glDeleteTextures(1, &p->lut_texture);
            p->lut_texture = 0;
        }
        p->lut_size = 0;
        return CX_OK;
    }
    if (size < 2 || size > 64) {
        set_error("LUT size outside 2..64");
        return CX_ERR_ARG;
    }
    if (!require_gl()) return CX_ERR_GL;
    const mason::StateGuard guard("post lut");
    const gl::Api& g = gl::api();
    // The 3D order (r fastest, then g, then b) laid out as a strip: blue slices side by side.
    size_t n = static_cast<size_t>(size);
    std::vector<uint8_t> strip(n * n * n * 4);
    for (size_t b = 0; b < n; b++) {
        for (size_t gr = 0; gr < n; gr++) {
            for (size_t r = 0; r < n; r++) {
                const uint8_t* from = rgba + ((b * n + gr) * n + r) * 4;
                uint8_t* to = strip.data() + (gr * n * n + b * n + r) * 4;
                std::copy(from, from + 4, to);
            }
        }
    }
    gl::GLint active = 0, bound = 0, alignment = 4;
    g.glGetIntegerv(gl::ACTIVE_TEXTURE, &active);
    g.glActiveTexture(gl::TEXTURE0);
    g.glGetIntegerv(gl::TEXTURE_BINDING_2D, &bound);
    g.glGetIntegerv(gl::UNPACK_ALIGNMENT, &alignment);
    g.glPixelStorei(gl::UNPACK_ALIGNMENT, 4);
    if (p->lut_texture == 0) g.glGenTextures(1, &p->lut_texture);
    g.glBindTexture(gl::TEXTURE_2D, p->lut_texture);
    g.glTexImage2D(gl::TEXTURE_2D, 0, static_cast<gl::GLint>(gl::RGBA8), size * size, size, 0, gl::RGBA,
                   gl::UNSIGNED_BYTE, strip.data());
    g.glTexParameteri(gl::TEXTURE_2D, gl::TEXTURE_MIN_FILTER, static_cast<gl::GLint>(gl::LINEAR));
    g.glTexParameteri(gl::TEXTURE_2D, gl::TEXTURE_MAG_FILTER, static_cast<gl::GLint>(gl::LINEAR));
    g.glTexParameteri(gl::TEXTURE_2D, gl::TEXTURE_WRAP_S, static_cast<gl::GLint>(gl::CLAMP_TO_EDGE));
    g.glTexParameteri(gl::TEXTURE_2D, gl::TEXTURE_WRAP_T, static_cast<gl::GLint>(gl::CLAMP_TO_EDGE));
    g.glPixelStorei(gl::UNPACK_ALIGNMENT, alignment);
    g.glBindTexture(gl::TEXTURE_2D, static_cast<gl::GLuint>(bound));
    g.glActiveTexture(static_cast<gl::GLenum>(active));
    p->lut_size = size;
    return CX_OK;
}

int32_t cx_post_ambient_attach(cx_post* p, uint32_t fbo, int32_t width, int32_t height) {
    clear_error();
    if (p == nullptr || fbo == 0 || width <= 0 || height <= 0) {
        set_error("null post stack, framebuffer 0 or an empty size");
        return CX_ERR_ARG;
    }
    p->ambient_attached_to = 0;  // a new or recreated framebuffer: attach again
    p->ambient_fbo = fbo;
    p->ambient_width = width;
    p->ambient_height = height;
    if (p->settings.ao == 0 && p->ambient_texture == 0) return CX_OK;  // allocated when AO turns on
    if (!require_gl()) return CX_ERR_GL;
    const mason::StateGuard guard("post ambient attach");
    return ensure_ambient(p) ? CX_OK : CX_ERR_GL;
}

int32_t cx_post_begin_frame(cx_post* p, uint32_t fbo) {
    clear_error();
    if (p == nullptr || fbo == 0) {
        set_error("null post stack or framebuffer 0");
        return CX_ERR_ARG;
    }
    if (p->settings.ao == 0 || p->ambient_fbo != fbo) return CX_OK;
    if (!require_gl()) return CX_ERR_GL;
    const mason::StateGuard guard("post begin frame");
    if (!ensure_ambient(p)) return CX_ERR_GL;
    const gl::Api& g = gl::api();
    FboScope scope(fbo);
    bool scissor = g.glIsEnabled(gl::SCISSOR_TEST) != 0;
    gl::GLboolean mask[4] = {1, 1, 1, 1};
    g.glGetBooleanv(gl::COLOR_WRITEMASK, mask);
    g.glDisable(gl::SCISSOR_TEST);
    g.glColorMask(gl::TRUE_, gl::TRUE_, gl::TRUE_, gl::TRUE_);
    const gl::GLenum both[2] = {gl::COLOR_ATTACHMENT0, gl::COLOR_ATTACHMENT1};
    g.glDrawBuffers(2, both);
    const gl::GLfloat zero[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    g.glClearBufferfv(gl::COLOR, 1, zero);
    const gl::GLenum first[2] = {gl::COLOR_ATTACHMENT0, gl::NONE};
    g.glDrawBuffers(2, first);
    g.glColorMask(mask[0], mask[1], mask[2], mask[3]);
    if (scissor) g.glEnable(gl::SCISSOR_TEST);
    return CX_OK;
}

int32_t cx_post_ambient_capture(cx_post* p, uint32_t fbo, int32_t on) {
    clear_error();
    if (p == nullptr || fbo == 0) {
        set_error("null post stack or framebuffer 0");
        return CX_ERR_ARG;
    }
    // Nothing attached here: this framebuffer has never had more than its first draw buffer.
    if (p->ambient_attached_to != fbo) return CX_OK;
    if (!require_gl()) return CX_ERR_GL;
    const mason::StateGuard guard("post ambient capture");
    const gl::Api& g = gl::api();
    FboScope scope(fbo);
    const gl::GLenum buffers[2] = {gl::COLOR_ATTACHMENT0,
                                   on != 0 && ambient_ready(p, fbo) ? gl::COLOR_ATTACHMENT1 : gl::NONE};
    g.glDrawBuffers(2, buffers);
    return CX_OK;
}

int32_t cx_post_ambient_occlusion(cx_post* p, const cx_post_ao_frame* f) {
    clear_error();
    if (p == nullptr || f == nullptr || f->scene_color == 0 || f->scene_depth == 0 || f->width <= 0
        || f->height <= 0) {
        set_error("null post stack or frame, a texture 0 or an empty size");
        return CX_ERR_ARG;
    }
    if (p->settings.ao == 0 || p->ambient_texture == 0 || p->ambient_texture_width != f->width
        || p->ambient_texture_height != f->height) {
        return CX_OK;
    }
    if (!require_gl()) return CX_ERR_GL;
    const gl::Api& g = gl::api();
    const cx_post_settings& s = p->settings;
    const float* P = f->projection;
    if (P[0] == 0.0f || P[5] == 0.0f) {
        set_error("the projection is not a perspective projection");
        return CX_ERR_ARG;
    }
    gl::GLsizei hw = std::max(1, (f->width + 1) / 2);
    gl::GLsizei hh = std::max(1, (f->height + 1) / 2);

    const mason::StateGuard guard("post ambient occlusion");
    SavedState saved;
    saved.save();
    int32_t result = CX_OK;
    g.glDisable(gl::DEPTH_TEST);
    g.glDepthMask(gl::FALSE_);
    g.glDisable(gl::BLEND);
    g.glDisable(gl::CULL_FACE);
    g.glDisable(gl::SCISSOR_TEST);
    g.glColorMask(gl::TRUE_, gl::TRUE_, gl::TRUE_, gl::TRUE_);

    if (!ensure_target(p->ao_a, hw, hh, gl::RG16F) || !ensure_target(p->ao_b, hw, hh, gl::RG16F)) {
        result = CX_ERR_GL;
    } else {
        auto set_depth = [&](gl::GLuint program) {
            uniform2i(program, "fullSize", f->width, f->height);
            uniform2f(program, "depthParams", P[10], P[14]);
            uniform4f(program, "projInfo", 1.0f / P[0], 1.0f / P[5], P[8], P[9]);
        };
        // 1. occlusion at half resolution
        p->ao_a.bind();
        g.glUseProgram(p->ao);
        bind_texture(0, f->scene_depth);
        set_depth(p->ao);
        uniform1f(p->ao, "radius", s.ao_radius);
        uniform1f(p->ao, "projScale", 0.5f * static_cast<float>(f->height) * P[5]);
        uniform1f(p->ao, "bias", s.ao_bias);
        uniform1i(p->ao, "directions", kAoDirections[s.ao_quality]);
        uniform1i(p->ao, "steps", kAoSteps[s.ao_quality]);
        uniform1f(p->ao, "noiseOffset", static_cast<float>(f->frame_index % 64u) * 5.588238f);
        uniform2f(p->ao, "fade", s.ao_fade_start, s.ao_fade_end);
        p->quad.draw();
        // 2. depth-aware blur, both axes
        g.glUseProgram(p->ao_blur);
        uniform1f(p->ao_blur, "sharpness", 8.0f);
        p->ao_b.bind();
        bind_texture(0, p->ao_a.texture);
        uniform2i(p->ao_blur, "axis", 1, 0);
        p->quad.draw();
        p->ao_a.bind();
        bind_texture(0, p->ao_b.texture);
        uniform2i(p->ao_blur, "axis", 0, 1);
        p->quad.draw();
        // 3. subtract the occluded ambient light from the scene colour
        if (p->ao_fbo == 0) g.glGenFramebuffers(1, &p->ao_fbo);
        g.glBindFramebuffer(gl::FRAMEBUFFER, p->ao_fbo);
        g.glFramebufferTexture2D(gl::FRAMEBUFFER, gl::COLOR_ATTACHMENT0, gl::TEXTURE_2D, f->scene_color, 0);
        gl::GLenum status = g.glCheckFramebufferStatus(gl::FRAMEBUFFER);
        if (status != gl::FRAMEBUFFER_COMPLETE) {
            set_error("the scene colour cannot be drawn into (status " + std::to_string(status) + ")");
            result = CX_ERR_GL;
        } else {
            g.glViewport(0, 0, f->width, f->height);
            g.glEnable(gl::BLEND);
            g.glBlendEquationSeparate(gl::FUNC_REVERSE_SUBTRACT, gl::FUNC_REVERSE_SUBTRACT);
            g.glBlendFuncSeparate(gl::ONE, gl::ONE, gl::ONE, gl::ONE);
            g.glUseProgram(p->ao_apply);
            bind_texture(0, p->ao_a.texture);
            bind_texture(1, p->ambient_texture);
            bind_texture(2, f->scene_depth);
            set_depth(p->ao_apply);
            uniform1f(p->ao_apply, "strength", s.ao_strength);
            uniform1f(p->ao_apply, "power", s.ao_power);
            uniform1f(p->ao_apply, "tagTolerance", s.ao_tag_tolerance);
            p->quad.draw();
        }
        // Detach, so the host's texture is never left attached to a framebuffer it does not know.
        g.glFramebufferTexture2D(gl::FRAMEBUFFER, gl::COLOR_ATTACHMENT0, gl::TEXTURE_2D, 0, 0);
    }
    saved.restore();
    return result;
}

int32_t cx_post_finish(cx_post* p, const cx_post_frame* f) {
    clear_error();
    if (p == nullptr || f == nullptr || f->scene_color == 0 || f->width <= 0 || f->height <= 0) {
        set_error("null post stack or frame, scene texture 0 or an empty size");
        return CX_ERR_ARG;
    }
    if (!require_gl()) return CX_ERR_GL;
    mason::StateGuard guard("post finish",
                            mason::kResetsDepth | mason::kResetsBlend | mason::kResetsActiveTexture
                                | mason::kResetsProgram | mason::kResetsVertexArray);
    guard.resets_unit(0).resets_unit(1).resets_unit(2);
    const gl::Api& g = gl::api();
    const cx_post_settings& s = p->settings;

    gl::GLint host_fbo = 0;
    gl::GLint viewport[4] = {0, 0, 0, 0};
    g.glGetIntegerv(gl::DRAW_FRAMEBUFFER_BINDING, &host_fbo);
    g.glGetIntegerv(gl::VIEWPORT, viewport);
    g.glDisable(gl::DEPTH_TEST);
    g.glDepthMask(gl::FALSE_);
    g.glDisable(gl::BLEND);

    int32_t result = CX_OK;
    gl::GLuint scene = resolve_taa(p, *f, result);
    int levels = draw_bloom(p, *f, scene);
    if (levels < 0) {
        result = CX_ERR_GL;
        levels = 0;
    }

    bool fxaa = s.aa == CX_AA_FXAA;
    bool smaa = s.aa == CX_AA_SMAA;
    if (smaa && !ensure_smaa(p, s.aa_quality)) {
        result = CX_ERR_SHADER;
        smaa = false;
    }
    if (smaa && (!ensure_target(p->smaa_edges, f->width, f->height, gl::RG8)
                 || !ensure_target(p->smaa_weights, f->width, f->height, gl::RGBA8))) {
        result = CX_ERR_GL;
        smaa = false;
    }
    if ((fxaa || smaa) && !ensure_target(p->ldr, f->width, f->height, gl::RGBA8)) {
        result = CX_ERR_GL;
        fxaa = false;
        smaa = false;
    }
    if (!smaa && p->smaa_edges.fbo != 0) {
        p->smaa_edges.destroy();
        p->smaa_weights.destroy();
    }
    if (fxaa || smaa) {
        p->ldr.bind();
    } else {
        g.glBindFramebuffer(gl::DRAW_FRAMEBUFFER, static_cast<gl::GLuint>(host_fbo));
        g.glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
    }

    g.glUseProgram(p->tonemap);
    bind_texture(2, p->lut_size > 1 ? p->lut_texture : 0);
    bind_texture(1, levels > 0 ? p->bloom_levels[0].texture : 0);
    bind_texture(0, scene);
    uniform1f(p->tonemap, "exposure", f->exposure);
    uniform1f(p->tonemap, "nightAdaptation", f->night_adaptation);
    uniform1f(p->tonemap, "bloomIntensity", levels > 0 ? s.bloom_intensity / static_cast<float>(levels) : 0.0f);
    uniform1i(p->tonemap, "toneMapper", s.tonemapper);
    uniform1i(p->tonemap, "gradeEnabled", s.grade);
    uniform3f(p->tonemap, "gradeLift", s.lift);
    uniform3f(p->tonemap, "gradeGamma", s.gamma);
    uniform3f(p->tonemap, "gradeGain", s.gain);
    uniform1f(p->tonemap, "gradeSaturation", s.saturation);
    uniform1i(p->tonemap, "lutSize", p->lut_size > 1 ? p->lut_size : 0);
    uniform1f(p->tonemap, "lutStrength", s.lut_strength);
    uniform1i(p->tonemap, "writeLuma", fxaa ? 1 : 0);
    p->quad.draw();

    if (fxaa) {
        g.glBindFramebuffer(gl::DRAW_FRAMEBUFFER, static_cast<gl::GLuint>(host_fbo));
        g.glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
        g.glUseProgram(p->fxaa);
        bind_texture(0, p->ldr.texture);
        uniform2f(p->fxaa, "texel", 1.0f / static_cast<float>(f->width), 1.0f / static_cast<float>(f->height));
        uniform1f(p->fxaa, "subpixel", s.fxaa_subpixel);
        uniform1f(p->fxaa, "edgeThreshold", kFxaaEdgeThreshold[s.aa_quality]);
        uniform1f(p->fxaa, "edgeThresholdMin", kFxaaEdgeThresholdMin[s.aa_quality]);
        uniform1i(p->fxaa, "searchSteps", kFxaaStepCount[s.aa_quality]);
        uniform1fv(p->fxaa, "stepSizes", 12, kFxaaSteps[s.aa_quality]);
        p->quad.draw();
    }

    if (smaa) {
        const int q = s.aa_quality;
        const float w = static_cast<float>(f->width), h = static_cast<float>(f->height);
        const gl::GLfloat zero[4] = {0.0f, 0.0f, 0.0f, 0.0f};
        // 1. edges (pixels without one are discarded: clear first)
        p->smaa_edges.bind();
        g.glClearBufferfv(gl::COLOR, 0, zero);
        g.glUseProgram(p->smaa_edge[q]);
        uniform4f(p->smaa_edge[q], "rtMetrics", 1.0f / w, 1.0f / h, w, h);
        bind_texture(0, p->ldr.texture);
        p->quad.draw();
        // 2. blending weights
        p->smaa_weights.bind();
        g.glClearBufferfv(gl::COLOR, 0, zero);
        g.glUseProgram(p->smaa_weight[q]);
        uniform4f(p->smaa_weight[q], "rtMetrics", 1.0f / w, 1.0f / h, w, h);
        bind_texture(2, p->smaa_search);
        bind_texture(1, p->smaa_area);
        bind_texture(0, p->smaa_edges.texture);
        p->quad.draw();
        // 3. neighbourhood blending into the host's framebuffer
        g.glBindFramebuffer(gl::DRAW_FRAMEBUFFER, static_cast<gl::GLuint>(host_fbo));
        g.glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
        g.glUseProgram(p->smaa_blend[q]);
        uniform4f(p->smaa_blend[q], "rtMetrics", 1.0f / w, 1.0f / h, w, h);
        bind_texture(2, 0);
        bind_texture(1, p->smaa_weights.texture);
        bind_texture(0, p->ldr.texture);
        p->quad.draw();
    }
    if (s.aa == CX_AA_TAA) p->taa_index++;

    // What cx_tonemap_draw leaves, with the host's framebuffer and viewport back.
    g.glBindFramebuffer(gl::DRAW_FRAMEBUFFER, static_cast<gl::GLuint>(host_fbo));
    g.glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
    g.glUseProgram(0);
    bind_texture(2, 0);
    bind_texture(1, 0);
    bind_texture(0, 0);
    return result;
}

int32_t cx_post_jitter(const cx_post* p, int32_t width, int32_t height, float out[2]) {
    clear_error();
    if (p == nullptr || out == nullptr || width <= 0 || height <= 0) {
        set_error("null post stack or output, or an empty size");
        return CX_ERR_ARG;
    }
    if (p->settings.aa != CX_AA_TAA) {
        out[0] = 0.0f;
        out[1] = 0.0f;
        return CX_OK;
    }
    jitter_for(p, width, height, out);
    return CX_OK;
}

uint32_t cx_post_texture(const cx_post* p, int32_t which) {
    if (p == nullptr) return 0;
    switch (which) {
        case CX_POST_TEXTURE_AMBIENT:
            return p->ambient_texture;
        case CX_POST_TEXTURE_AO:
            return p->ao_a.texture;
        case CX_POST_TEXTURE_BLOOM:
            return p->bloom_count > 0 ? p->bloom_levels[0].texture : 0;
        case CX_POST_TEXTURE_TAA:
            return p->taa_valid ? p->taa_history[p->taa_latest].texture : 0;
        case CX_POST_TEXTURE_SMAA_EDGES:
            return p->smaa_edges.texture;
        case CX_POST_TEXTURE_SMAA_WEIGHTS:
            return p->smaa_weights.texture;
        default:
            return 0;
    }
}

void cx_post_destroy(cx_post* p) {
    if (p == nullptr) return;
    release(p);
    delete p;
}

}  // extern "C"

// ---------------------------------------------------------------------------------------------
// God rays (cx_godrays_*): the Java GodRaysEffect, operation for operation.
// ---------------------------------------------------------------------------------------------

namespace {

// Radial blur tuning (godrays_blur.frag) and the edge fade, as GodRaysEffect had them.
constexpr float kGodRaysDecay = 0.95f;
constexpr float kGodRaysDensity = 0.9f;
constexpr float kGodRaysWeight = 0.06f;
constexpr float kGodRaysBaseExposure = 0.8f;
constexpr float kGodRaysEdgeFadeStart = 0.45f;
constexpr float kGodRaysEdgeFadeEnd = 0.95f;
constexpr float kGodRaysMinStrength = 0.001f;

// JOML's Vector4f.mul(Matrix4f) (mulGeneric; the affine, translation and identity paths give the
// same bits for these inputs): v' = M v with Math.fma in this nesting. m is column-major.
void joml_mul(const float m[16], float v[4]) {
    float x = v[0], y = v[1], z = v[2], w = v[3];
    v[0] = std::fma(m[0], x, std::fma(m[4], y, std::fma(m[8], z, m[12] * w)));
    v[1] = std::fma(m[1], x, std::fma(m[5], y, std::fma(m[9], z, m[13] * w)));
    v[2] = std::fma(m[2], x, std::fma(m[6], y, std::fma(m[10], z, m[14] * w)));
    v[3] = std::fma(m[3], x, std::fma(m[7], y, std::fma(m[11], z, m[15] * w)));
}

float smoothstepf(float edge0, float edge1, float x) {
    float t = std::min(std::max((x - edge0) / (edge1 - edge0), 0.0f), 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

}  // namespace

struct cx_godrays {
    FullscreenTriangle quad;
    gl::GLuint occlusion = 0;
    gl::GLuint blur = 0;
    ColorTarget mask;  // half resolution, RGBA8, as GodRaysEffect's RenderTarget
    bool drew = false;
};

extern "C" {

cx_godrays* cx_godrays_create(const char* vert, const char* occlusion, const char* blur) {
    clear_error();
    if (vert == nullptr || occlusion == nullptr || blur == nullptr) {
        set_error("a shader source is missing");
        return nullptr;
    }
    if (!require_gl()) return nullptr;
    cx_godrays* r = new (std::nothrow) cx_godrays();
    if (r == nullptr) {
        set_error("out of memory");
        return nullptr;
    }
    const mason::StateGuard guard("god rays create");
    if (!r->quad.create()) {
        delete r;
        return nullptr;
    }
    r->occlusion = link_program(vert, occlusion, "godrays occlusion");
    r->blur = r->occlusion != 0 ? link_program(vert, blur, "godrays blur") : 0;
    if (r->blur == 0) {
        cx_godrays_destroy(r);
        return nullptr;
    }
    return r;
}

int32_t cx_godrays_apply(cx_godrays* r, const cx_godrays_frame* f) {
    clear_error();
    if (r == nullptr || f == nullptr || f->width <= 0 || f->height <= 0) {
        set_error("null god rays or frame, or an empty size");
        return CX_ERR_ARG;
    }
    r->drew = false;
    if (f->scene_depth == 0 || f->strength <= kGodRaysMinStrength) return CX_OK;

    // The sun direction (at infinity, w = 0) into view space, then clip space.
    float sun[4] = {f->sun_direction[0], f->sun_direction[1], f->sun_direction[2], 0.0f};
    joml_mul(f->view, sun);
    if (sun[2] >= 0.0f) return CX_OK;  // behind the camera (view space looks down -Z)
    joml_mul(f->projection, sun);
    if (sun[3] <= 0.0f) return CX_OK;
    float ndc_x = sun[0] / sun[3];
    float ndc_y = sun[1] / sun[3];
    float edge_distance = std::max(std::fabs(ndc_x), std::fabs(ndc_y));
    float edge_fade = 1.0f - smoothstepf(kGodRaysEdgeFadeStart, kGodRaysEdgeFadeEnd, edge_distance);
    float strength = f->strength * edge_fade;
    if (strength <= kGodRaysMinStrength) return CX_OK;
    float sun_u = ndc_x * 0.5f + 0.5f;
    float sun_v = ndc_y * 0.5f + 0.5f;

    if (!require_gl()) return CX_ERR_GL;
    const mason::StateGuard guard("god rays", 0, mason::kLeavesViewport);
    const gl::Api& g = gl::api();
    SavedState saved;
    saved.save();  // before the mask is (re)allocated: creating it binds framebuffer 0
    if (!ensure_target(r->mask, std::max(1, f->width / 2), std::max(1, f->height / 2), gl::RGBA8)) {
        saved.restore();
        return CX_ERR_GL;
    }
    g.glDisable(gl::DEPTH_TEST);
    g.glDepthMask(gl::FALSE_);
    g.glDisable(gl::BLEND);
    g.glDisable(gl::CULL_FACE);
    g.glDisable(gl::SCISSOR_TEST);
    g.glColorMask(gl::TRUE_, gl::TRUE_, gl::TRUE_, gl::TRUE_);

    // Pass A: the half-resolution mask from the scene depth.
    r->mask.bind();
    g.glUseProgram(r->occlusion);
    bind_texture(1, f->sky_transmittance);
    bind_texture(0, f->scene_depth);
    uniform1i(r->occlusion, "depthTex", 0);
    uniform2f(r->occlusion, "sunUv", sun_u, sun_v);
    uniform1f(r->occlusion, "aspect", static_cast<float>(f->width) / static_cast<float>(f->height));
    uniform1i(r->occlusion, "skyTransmittance", 1);
    uniform1i(r->occlusion, "hasTransmittance", f->sky_transmittance != 0 ? 1 : 0);
    uniform3f(r->occlusion, "sunColor", f->sun_color);
    r->quad.draw();

    // Pass B: the radial blur, added into the host's framebuffer (the HDR scene).
    g.glBindFramebuffer(gl::DRAW_FRAMEBUFFER, static_cast<gl::GLuint>(saved.draw_fbo));
    g.glViewport(0, 0, f->width, f->height);
    g.glEnable(gl::BLEND);
    g.glBlendEquationSeparate(gl::FUNC_ADD, gl::FUNC_ADD);
    g.glBlendFuncSeparate(gl::ONE, gl::ONE, gl::ONE, gl::ONE);
    g.glUseProgram(r->blur);
    bind_texture(1, 0);
    bind_texture(0, r->mask.texture);
    uniform1i(r->blur, "occlusionTex", 0);
    uniform2f(r->blur, "sunUv", sun_u, sun_v);
    uniform1f(r->blur, "exposure", kGodRaysBaseExposure * strength);
    uniform1f(r->blur, "decay", kGodRaysDecay);
    uniform1f(r->blur, "density", kGodRaysDensity);
    uniform1f(r->blur, "weight", kGodRaysWeight);
    r->quad.draw();

    saved.restore();
    g.glViewport(0, 0, f->width, f->height);
    r->drew = true;
    return CX_OK;
}

int32_t cx_godrays_drew(const cx_godrays* r) { return r != nullptr && r->drew ? 1 : 0; }

void cx_godrays_destroy(cx_godrays* r) {
    if (r == nullptr) return;
    if (gl::loaded()) {
        const gl::Api& g = gl::api();
        if (r->occlusion != 0) g.glDeleteProgram(r->occlusion);
        if (r->blur != 0) g.glDeleteProgram(r->blur);
        r->mask.destroy();
        r->quad.destroy();
    }
    delete r;
}

}  // extern "C"
