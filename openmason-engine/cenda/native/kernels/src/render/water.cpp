// The water pass (cx_water_*, include/cenda/render.h; OpenMason #124): a single-layer water
// surface shaded opaque from copies of the scene behind it. This file owns what is the same for
// every host: the scene colour and depth copies, the GL state of the two stages (a depth
// prepass so exactly one water layer is shaded, then the colour stage), the uniforms of the
// engine's water GLSL, and the wave lattice's exact origin phases. The host draws its own water
// meshes between the calls and keeps every value of the look as data (cx_water_settings).

#include "cenda/render.h"

#include "gl_guard.hpp"
#include "gl_util.hpp"
#include "scene_copy.hpp"

#include <cmath>
#include <cstring>
#include <new>

using namespace cenda;
using namespace cenda::render;

namespace {

constexpr double kTwoPi = 6.283185307179586476925286766559;

double mod_two_pi(double v) {
    double r = std::fmod(v, kTwoPi);
    return r < 0.0 ? r + kTwoPi : r;
}

bool finite3(const float v[3]) { return std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]); }

bool valid(const cx_water_settings& s) {
    if (s.wave_count < 0 || s.wave_count > CX_WATER_MAX_WAVES) return false;
    for (int i = 0; i < s.wave_count; i++) {
        const cx_water_wave& w = s.waves[i];
        if (!std::isfinite(w.dir_x) || !std::isfinite(w.dir_z) || !std::isfinite(w.wavenumber)
            || !std::isfinite(w.amplitude) || !std::isfinite(w.speed)) {
            return false;
        }
    }
    if (!finite3(s.absorption) || !finite3(s.scatter_color) || !finite3(s.foam_color)) return false;
    const float scalars[] = {s.scatter_density, s.scatter_sun,      s.ior,               s.roughness,
                             s.far_roughness,   s.sun_specular,     s.refraction_strength, s.reflection_strength,
                             s.ssr_distance,    s.detail_scale,     s.detail_strength,   s.detail_speed,
                             s.detail_fade,     s.foam_depth,       s.foam_strength,     s.caustics_strength,
                             s.caustics_scale,  s.caustics_depth,   s.pattern_period};
    for (float v : scalars) {
        if (!std::isfinite(v)) return false;
    }
    if (s.ior < 1.0f) return false;
    if (!(s.roughness > 0.0f && s.roughness <= 1.0f)) return false;
    if (!(s.far_roughness > 0.0f && s.far_roughness <= 1.0f)) return false;
    if (s.ssr_steps < 0 || s.ssr_steps > 64) return false;
    if (!(s.pattern_period > 0.0f)) return false;
    return true;
}

// The origin modulo the pattern period, exact in integers for a whole-block period (the usual
// case) and in double otherwise.
float origin_residue(int64_t origin, float period) {
    double whole = std::floor(static_cast<double>(period));
    if (whole == static_cast<double>(period) && whole >= 1.0 && whole < 9.0e15) {
        int64_t p = static_cast<int64_t>(whole);
        int64_t r = origin % p;
        if (r < 0) r += p;
        return static_cast<float>(r);
    }
    double r = std::fmod(static_cast<double>(origin), static_cast<double>(period));
    if (r < 0.0) r += static_cast<double>(period);
    return static_cast<float>(r);
}

// Every uniform the pass sets, looked up once per program.
enum Uniform {
    U_PROJECTION,
    U_VIEW,
    U_INV_PROJECTION,
    U_VIEWPORT,
    U_CAMERA_POS,
    U_RENDER_ORIGIN,
    U_TIME,
    U_WAVES_ENABLED,
    U_UNDERWATER,
    U_FOG_SPHERICAL,
    U_WAVE_FADE_END,
    U_WAVE_COUNT,
    U_WAVE,
    U_WAVE_PHASE,
    U_SUN_DIRECTION,
    U_SUN_COLOR,
    U_AMBIENT_LIGHT,
    U_SKY_HORIZON,
    U_SKY_ZENITH,
    U_FOG_COLOR,
    U_FOG_START,
    U_FOG_END,
    U_UNDERWATER_COLOR,
    U_SCENE_DEPTH,
    U_SCENE_COLOR,
    U_LOD_FADE,
    U_ABSORPTION,
    U_SCATTER_COLOR,
    U_SCATTER_DENSITY,
    U_SCATTER_SUN,
    U_F0,
    U_ETA,
    U_ROUGHNESS,
    U_SUN_SPECULAR,
    U_REFRACTION_STRENGTH,
    U_REFLECTION_STRENGTH,
    U_SSR_STEPS,
    U_SSR_DISTANCE,
    U_DETAIL,
    U_FOAM_COLOR,
    U_FOAM,
    U_CAUSTICS,
    U_PATTERN_PERIOD,
    U_DEPTH_ONLY,
    U_COUNT
};

constexpr const char* kUniformNames[U_COUNT] = {
    "uProjection",     "uView",          "uInvProjection",      "uViewport",           "uCameraPos",
    "uRenderOrigin",   "uTime",          "uWavesEnabled",       "uUnderwater",         "uFogSpherical",
    "uWaveFadeEnd",    "uWaveCount",     "uWave",               "uWavePhase",          "uSunDirection",
    "uSunColor",       "uAmbientLight",  "uSkyHorizon",         "uSkyZenith",          "uFogColor",
    "uFogStart",       "uFogEnd",        "uUnderwaterColor",    "uSceneDepth",         "uSceneColor",
    "uLodFade",        "uAbsorption",    "uScatterColor",       "uScatterDensity",     "uScatterSun",
    "uF0",             "uEta",           "uRoughness",          "uSunSpecular",        "uRefractionStrength",
    "uReflectionStrength", "uSsrSteps",  "uSsrDistance",        "uDetail",             "uFoamColor",
    "uFoam",           "uCaustics",      "uPatternPeriod",      "uDepthOnly"};

// GL state cx_water_begin replaces and cx_water_end restores.
struct SavedState {
    bool depth_test = false;
    bool cull = false;
    bool blend = false;
    bool polygon_offset = false;
    gl::GLboolean depth_mask = 1;
    gl::GLboolean color_mask[4] = {1, 1, 1, 1};
    gl::GLint depth_func = 0;
    gl::GLfloat offset_factor = 0.0f;
    gl::GLfloat offset_units = 0.0f;
    gl::GLint program = 0;
    gl::GLint active_unit = 0;
    gl::GLint depth_unit_texture = 0;
    gl::GLint color_unit_texture = 0;
};

}  // namespace

struct cx_water {
    cx_water_settings settings{};

    SceneCopy scene;
    // The host's own scene copies (cx_water_set_scene), used instead of `scene`; 0 = none.
    gl::GLuint host_depth = 0;
    gl::GLuint host_color = 0;

    gl::GLuint program = 0;  // the program `locations` belong to
    gl::GLint locations[U_COUNT] = {};

    bool begun = false;
    int depth_unit = 0;
    int color_unit = 0;
    SavedState saved;
    mason::SplitGuard guard;

    void resolve(gl::GLuint next) {
        if (next == program) return;
        const gl::Api& g = gl::api();
        for (int i = 0; i < U_COUNT; i++) locations[i] = g.glGetUniformLocation(next, kUniformNames[i]);
        program = next;
    }

    gl::GLint at(Uniform u) const { return locations[u]; }

    void set1f(Uniform u, float v) const {
        if (at(u) >= 0) gl::api().glUniform1f(at(u), v);
    }
    void set1i(Uniform u, int v) const {
        if (at(u) >= 0) gl::api().glUniform1i(at(u), v);
    }
    void set2f(Uniform u, float a, float b) const {
        if (at(u) >= 0) gl::api().glUniform2f(at(u), a, b);
    }
    void set3f(Uniform u, const float v[3]) const {
        if (at(u) >= 0) gl::api().glUniform3f(at(u), v[0], v[1], v[2]);
    }
    void set3f(Uniform u, float a, float b, float c) const {
        if (at(u) >= 0) gl::api().glUniform3f(at(u), a, b, c);
    }
    void set4f(Uniform u, float a, float b, float c, float d) const {
        if (at(u) >= 0) gl::api().glUniform4f(at(u), a, b, c, d);
    }
    void set_matrix(Uniform u, const float m[16]) const {
        if (at(u) >= 0) gl::api().glUniformMatrix4fv(at(u), 1, gl::FALSE_, m);
    }

};

namespace {

void apply_stage(const cx_water* w, int32_t stage) {
    const gl::Api& g = gl::api();
    w->set1i(U_DEPTH_ONLY, stage == CX_WATER_STAGE_DEPTH ? 1 : 0);
    if (stage == CX_WATER_STAGE_DEPTH) {
        g.glColorMask(gl::FALSE_, gl::FALSE_, gl::FALSE_, gl::FALSE_);
        g.glDepthMask(gl::TRUE_);
    } else {
        g.glColorMask(gl::TRUE_, gl::TRUE_, gl::TRUE_, gl::TRUE_);
        g.glDepthMask(gl::FALSE_);
    }
}

}  // namespace

extern "C" {

int32_t cx_water_settings_default(cx_water_settings* out) {
    clear_error();
    if (out == nullptr) {
        set_error("null settings");
        return CX_ERR_ARG;
    }
    cx_water_settings s{};
    static constexpr cx_water_wave kWaves[5] = {
        {0.800f, 0.600f, 0.45f, 0.055f, 1.20f},  {-0.352f, 0.936f, 0.70f, 0.040f, 1.65f},
        {0.981f, -0.196f, 0.30f, 0.030f, 0.85f}, {-0.555f, -0.832f, 1.10f, 0.020f, 2.10f},
        {0.148f, 0.989f, 1.60f, 0.015f, 2.60f}};
    s.wave_count = 5;
    for (int i = 0; i < 5; i++) s.waves[i] = kWaves[i];
    s.absorption[0] = 0.45f;
    s.absorption[1] = 0.09f;
    s.absorption[2] = 0.06f;
    s.scatter_color[0] = 0.10f;
    s.scatter_color[1] = 0.34f;
    s.scatter_color[2] = 0.52f;
    s.scatter_density = 0.16f;
    s.scatter_sun = 0.35f;
    s.ior = 1.333f;
    s.roughness = 0.07f;
    s.far_roughness = 0.30f;
    s.sun_specular = 14.0f;
    s.refraction_strength = 0.035f;
    s.reflection_strength = 1.0f;
    s.ssr_steps = 24;
    s.ssr_distance = 96.0f;
    s.detail_scale = 0.35f;
    s.detail_strength = 0.22f;
    s.detail_speed = 0.06f;
    s.detail_fade = 160.0f;
    s.foam_color[0] = 0.92f;
    s.foam_color[1] = 0.96f;
    s.foam_color[2] = 1.0f;
    s.foam_depth = 0.55f;
    s.foam_strength = 0.55f;
    s.caustics_strength = 0.45f;
    s.caustics_scale = 0.55f;
    s.caustics_depth = 14.0f;
    s.pattern_period = 4096.0f;
    *out = s;
    return CX_OK;
}

int32_t cx_water_wave_phases(const cx_water_settings* settings, int64_t origin_x, int64_t origin_z,
                             float out[CX_WATER_MAX_WAVES]) {
    clear_error();
    if (settings == nullptr || out == nullptr || settings->wave_count < 0
        || settings->wave_count > CX_WATER_MAX_WAVES) {
        set_error("null settings or output, or a wave count out of range");
        return CX_ERR_ARG;
    }
    for (int i = 0; i < CX_WATER_MAX_WAVES; i++) out[i] = 0.0f;
    for (int i = 0; i < settings->wave_count; i++) {
        const cx_water_wave& w = settings->waves[i];
        // Each product is reduced before the sum: the error stays |origin| * 1e-16 rad.
        double k = static_cast<double>(w.wavenumber);
        double a = mod_two_pi(static_cast<double>(origin_x) * (static_cast<double>(w.dir_x) * k))
                   + mod_two_pi(static_cast<double>(origin_z) * (static_cast<double>(w.dir_z) * k));
        out[i] = static_cast<float>(mod_two_pi(a));
    }
    return CX_OK;
}

float cx_water_wave_height(const cx_water_settings* settings, double x, double z, float time) {
    if (settings == nullptr || settings->wave_count < 0 || settings->wave_count > CX_WATER_MAX_WAVES) return 0.0f;
    double h = 0.0;
    for (int i = 0; i < settings->wave_count; i++) {
        const cx_water_wave& w = settings->waves[i];
        double k = static_cast<double>(w.wavenumber);
        double phase = mod_two_pi(x * (static_cast<double>(w.dir_x) * k))
                       + mod_two_pi(z * (static_cast<double>(w.dir_z) * k));
        h += static_cast<double>(w.amplitude)
             * std::sin(phase + static_cast<double>(time) * static_cast<double>(w.speed));
    }
    return static_cast<float>(h);
}

cx_water* cx_water_create(void) {
    clear_error();
    if (!require_gl()) return nullptr;
    cx_water* w = new (std::nothrow) cx_water();
    if (w == nullptr) {
        set_error("out of memory");
        return nullptr;
    }
    cx_water_settings_default(&w->settings);
    return w;
}

int32_t cx_water_set_settings(cx_water* w, const cx_water_settings* settings) {
    clear_error();
    if (w == nullptr || settings == nullptr) {
        set_error("null water pass or settings");
        return CX_ERR_ARG;
    }
    if (!valid(*settings)) {
        set_error("water settings out of range (wave_count 0..8, ssr_steps 0..64, ior >= 1, roughness in "
                  "(0, 1], pattern_period > 0, finite values)");
        return CX_ERR_ARG;
    }
    w->settings = *settings;
    return CX_OK;
}

int32_t cx_water_get_settings(const cx_water* w, cx_water_settings* out) {
    clear_error();
    if (w == nullptr || out == nullptr) {
        set_error("null water pass or output");
        return CX_ERR_ARG;
    }
    *out = w->settings;
    return CX_OK;
}

int32_t cx_water_begin(cx_water* w, uint32_t program, const cx_water_frame* frame) {
    clear_error();
    if (w == nullptr || frame == nullptr || program == 0) {
        set_error("null water pass or frame, or program 0");
        return CX_ERR_ARG;
    }
    if (w->begun) {
        set_error("a water pass is already begun: call cx_water_end first");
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
    w->guard.begin("water", 0, mason::kLeavesHostDraws)
        .checks_unit(frame->scene_depth_unit)
        .checks_unit(frame->scene_color_unit);
    const gl::Api& g = gl::api();
    const cx_water_settings& s = w->settings;

    SavedState& saved = w->saved;
    saved.depth_test = g.glIsEnabled(gl::DEPTH_TEST) != 0;
    saved.cull = g.glIsEnabled(gl::CULL_FACE) != 0;
    saved.blend = g.glIsEnabled(gl::BLEND) != 0;
    saved.polygon_offset = g.glIsEnabled(gl::POLYGON_OFFSET_FILL) != 0;
    g.glGetBooleanv(gl::DEPTH_WRITEMASK, &saved.depth_mask);
    g.glGetBooleanv(gl::COLOR_WRITEMASK, saved.color_mask);
    g.glGetIntegerv(gl::DEPTH_FUNC, &saved.depth_func);
    g.glGetFloatv(gl::POLYGON_OFFSET_FACTOR, &saved.offset_factor);
    g.glGetFloatv(gl::POLYGON_OFFSET_UNITS, &saved.offset_units);
    g.glGetIntegerv(gl::CURRENT_PROGRAM, &saved.program);
    g.glGetIntegerv(gl::ACTIVE_TEXTURE, &saved.active_unit);
    w->depth_unit = frame->scene_depth_unit;
    w->color_unit = frame->scene_color_unit;
    g.glActiveTexture(gl::TEXTURE0 + static_cast<gl::GLenum>(w->depth_unit));
    g.glGetIntegerv(gl::TEXTURE_BINDING_2D, &saved.depth_unit_texture);
    g.glActiveTexture(gl::TEXTURE0 + static_cast<gl::GLenum>(w->color_unit));
    g.glGetIntegerv(gl::TEXTURE_BINDING_2D, &saved.color_unit_texture);

    gl::GLint viewport[4] = {0, 0, 0, 0};
    g.glGetIntegerv(gl::VIEWPORT, viewport);
    if (w->host_depth != 0) {
        w->scene.release();
        g.glActiveTexture(gl::TEXTURE0 + static_cast<gl::GLenum>(w->depth_unit));
        g.glBindTexture(gl::TEXTURE_2D, w->host_depth);
        g.glActiveTexture(gl::TEXTURE0 + static_cast<gl::GLenum>(w->color_unit));
        g.glBindTexture(gl::TEXTURE_2D, w->host_color);
    } else {
        w->scene.copy(viewport, w->depth_unit, w->color_unit);
    }

    g.glEnable(gl::DEPTH_TEST);
    g.glDepthFunc(gl::LEQUAL);
    g.glDisable(gl::CULL_FACE);
    g.glDisable(gl::BLEND);
    g.glEnable(gl::POLYGON_OFFSET_FILL);
    g.glPolygonOffset(-1.0f, -1.0f);

    g.glUseProgram(program);
    w->resolve(program);
    w->set_matrix(U_PROJECTION, frame->projection);
    w->set_matrix(U_VIEW, frame->view);
    w->set_matrix(U_INV_PROJECTION, inv_projection);
    w->set4f(U_VIEWPORT, static_cast<float>(viewport[0]), static_cast<float>(viewport[1]),
             static_cast<float>(viewport[2] > 1 ? viewport[2] : 1), static_cast<float>(viewport[3] > 1 ? viewport[3] : 1));
    w->set3f(U_CAMERA_POS, frame->camera);
    w->set3f(U_RENDER_ORIGIN, origin_residue(frame->origin[0], s.pattern_period),
             origin_residue(frame->origin[1], s.pattern_period), origin_residue(frame->origin[2], s.pattern_period));
    w->set1f(U_TIME, frame->time);
    w->set1i(U_WAVES_ENABLED, (frame->flags & CX_WATER_WAVES) != 0 ? 1 : 0);
    w->set1i(U_UNDERWATER, (frame->flags & CX_WATER_UNDERWATER) != 0 ? 1 : 0);
    w->set1i(U_FOG_SPHERICAL, (frame->flags & CX_WATER_FOG_SPHERICAL) != 0 ? 1 : 0);
    w->set1f(U_WAVE_FADE_END, frame->wave_fade_end);
    w->set1i(U_WAVE_COUNT, s.wave_count);
    float waves[CX_WATER_MAX_WAVES * 4] = {};
    for (int i = 0; i < s.wave_count; i++) {
        waves[i * 4 + 0] = s.waves[i].dir_x * s.waves[i].wavenumber;
        waves[i * 4 + 1] = s.waves[i].dir_z * s.waves[i].wavenumber;
        waves[i * 4 + 2] = s.waves[i].amplitude;
        waves[i * 4 + 3] = s.waves[i].speed;
    }
    if (w->at(U_WAVE) >= 0) g.glUniform4fv(w->at(U_WAVE), CX_WATER_MAX_WAVES, waves);
    float phases[CX_WATER_MAX_WAVES];
    cx_water_wave_phases(&s, frame->origin[0], frame->origin[2], phases);
    if (w->at(U_WAVE_PHASE) >= 0) g.glUniform1fv(w->at(U_WAVE_PHASE), CX_WATER_MAX_WAVES, phases);
    w->set3f(U_SUN_DIRECTION, frame->sun_direction);
    w->set3f(U_SUN_COLOR, frame->sun_color);
    w->set1f(U_AMBIENT_LIGHT, frame->ambient);
    w->set3f(U_SKY_HORIZON, frame->sky_horizon);
    w->set3f(U_SKY_ZENITH, frame->sky_zenith);
    w->set3f(U_FOG_COLOR, frame->fog_color);
    w->set1f(U_FOG_START, frame->fog_start);
    w->set1f(U_FOG_END, frame->fog_end);
    w->set3f(U_UNDERWATER_COLOR, frame->underwater_color);
    w->set1i(U_SCENE_DEPTH, w->depth_unit);
    w->set1i(U_SCENE_COLOR, w->color_unit);
    w->set1f(U_LOD_FADE, 1.0f);
    w->set3f(U_ABSORPTION, s.absorption);
    w->set3f(U_SCATTER_COLOR, s.scatter_color);
    w->set1f(U_SCATTER_DENSITY, s.scatter_density);
    w->set1f(U_SCATTER_SUN, s.scatter_sun);
    // Schlick's reflectance at normal incidence between air and the medium.
    float f0 = (s.ior - 1.0f) / (s.ior + 1.0f);
    w->set1f(U_F0, f0 * f0);
    w->set1f(U_ETA, 1.0f / s.ior);
    w->set2f(U_ROUGHNESS, s.roughness, s.far_roughness);
    w->set1f(U_SUN_SPECULAR, s.sun_specular);
    w->set1f(U_REFRACTION_STRENGTH, s.refraction_strength);
    w->set1f(U_REFLECTION_STRENGTH, s.reflection_strength);
    w->set1i(U_SSR_STEPS, s.ssr_steps);
    w->set1f(U_SSR_DISTANCE, s.ssr_distance);
    w->set4f(U_DETAIL, s.detail_scale, s.detail_strength, s.detail_speed, s.detail_fade);
    w->set3f(U_FOAM_COLOR, s.foam_color);
    w->set2f(U_FOAM, s.foam_depth, s.foam_strength);
    w->set3f(U_CAUSTICS, s.caustics_strength, s.caustics_scale, s.caustics_depth);
    w->set1f(U_PATTERN_PERIOD, s.pattern_period);

    apply_stage(w, CX_WATER_STAGE_DEPTH);
    w->begun = true;
    return CX_OK;
}

int32_t cx_water_stage(cx_water* w, int32_t stage) {
    clear_error();
    if (w == nullptr || !w->begun || (stage != CX_WATER_STAGE_DEPTH && stage != CX_WATER_STAGE_COLOR)) {
        set_error("null water pass, no pass begun, or an unknown stage");
        return CX_ERR_ARG;
    }
    if (!require_gl()) return CX_ERR_GL;
    apply_stage(w, stage);
    return CX_OK;
}

int32_t cx_water_fade(cx_water* w, float fade) {
    clear_error();
    if (w == nullptr || !w->begun) {
        set_error("null water pass or no pass begun");
        return CX_ERR_ARG;
    }
    if (!require_gl()) return CX_ERR_GL;
    w->set1f(U_LOD_FADE, fade);
    return CX_OK;
}

int32_t cx_water_end(cx_water* w) {
    clear_error();
    if (w == nullptr || !w->begun) {
        set_error("null water pass or no pass begun");
        return CX_ERR_ARG;
    }
    if (!require_gl()) return CX_ERR_GL;
    const gl::Api& g = gl::api();
    const SavedState& saved = w->saved;
    g.glUseProgram(static_cast<gl::GLuint>(saved.program));
    g.glActiveTexture(gl::TEXTURE0 + static_cast<gl::GLenum>(w->color_unit));
    g.glBindTexture(gl::TEXTURE_2D, static_cast<gl::GLuint>(saved.color_unit_texture));
    g.glActiveTexture(gl::TEXTURE0 + static_cast<gl::GLenum>(w->depth_unit));
    g.glBindTexture(gl::TEXTURE_2D, static_cast<gl::GLuint>(saved.depth_unit_texture));
    g.glActiveTexture(static_cast<gl::GLenum>(saved.active_unit));
    if (saved.depth_test) g.glEnable(gl::DEPTH_TEST); else g.glDisable(gl::DEPTH_TEST);
    if (saved.cull) g.glEnable(gl::CULL_FACE); else g.glDisable(gl::CULL_FACE);
    if (saved.blend) g.glEnable(gl::BLEND); else g.glDisable(gl::BLEND);
    if (saved.polygon_offset) g.glEnable(gl::POLYGON_OFFSET_FILL); else g.glDisable(gl::POLYGON_OFFSET_FILL);
    g.glPolygonOffset(saved.offset_factor, saved.offset_units);
    g.glDepthFunc(static_cast<gl::GLenum>(saved.depth_func));
    g.glDepthMask(saved.depth_mask);
    g.glColorMask(saved.color_mask[0], saved.color_mask[1], saved.color_mask[2], saved.color_mask[3]);
    w->begun = false;
    w->guard.end();
    return CX_OK;
}

int32_t cx_water_textures(const cx_water* w, uint32_t out[2]) {
    clear_error();
    if (w == nullptr || out == nullptr) {
        set_error("null water pass or output");
        return CX_ERR_ARG;
    }
    out[0] = w->host_depth != 0 ? w->host_depth : w->scene.depth_texture;
    out[1] = w->host_color != 0 ? w->host_color : w->scene.color_texture;
    return CX_OK;
}

int32_t cx_water_set_scene(cx_water* w, uint32_t depth, uint32_t color) {
    clear_error();
    if (w == nullptr || (depth == 0) != (color == 0)) {
        set_error("null water pass, or only one of the two scene copies");
        return CX_ERR_ARG;
    }
    if (w->begun) {
        set_error("the scene copies cannot change inside a water pass");
        return CX_ERR_ARG;
    }
    w->host_depth = depth;
    w->host_color = color;
    return CX_OK;
}

void cx_water_destroy(cx_water* w) {
    if (w == nullptr) return;
    if (gl::loaded()) w->scene.release();
    delete w;
}

}  // extern "C"
