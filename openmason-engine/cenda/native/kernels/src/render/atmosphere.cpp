// The physically based sky's look-up tables (cx_atmosphere_*, include/cenda/render.h):
// Hillaire 2020, "A Scalable and Production Ready Sky and Atmosphere Rendering Technique".
// Ported from the Java engine's AtmosphereLuts / AtmosphereSettings (OpenMason 21a677e2) under
// the Java feature freeze: the same passes, the same GLSL (sky/atmosphere/*.frag), the same GL
// calls and state handling, so the tables come out texel for texel as before.
//
// Tables (RGBA32F: deep in twilight the sky's light falls to 1e-8 of the day's, below what half
// floats hold):
//  - transmittance (256x64): light surviving from a point to the top of the atmosphere;
//  - multiple scattering (32x32): light scattered more than once, all orders summed;
//  - sky view (192x108, one per light): the sky's radiance round the viewer.
// The first two depend only on the settings; the sky views are redrawn every update.

#include "cenda/render.h"

#include "gl_guard.hpp"
#include "gl_util.hpp"

#include <cmath>
#include <cstring>
#include <new>

using namespace cenda;
using namespace cenda::render;

namespace {

constexpr gl::GLint kInputUnit = 0;  // the passes bind their input tables on units 0 and 1

bool valid(const cx_atmosphere_settings& s) {
    return std::isfinite(s.bottom_radius) && std::isfinite(s.top_radius) && s.bottom_radius > 0.0f
           && s.top_radius > s.bottom_radius;
}

// atmosphere.glsl's uniforms (AtmosphereSettings.applyTo) on the current program.
void apply_settings(gl::GLuint program, const cx_atmosphere_settings& s) {
    uniform1f(program, "uBottomRadius", s.bottom_radius);
    uniform1f(program, "uTopRadius", s.top_radius);
    uniform3f(program, "uRayleighScattering", s.rayleigh_scattering);
    uniform1f(program, "uRayleighScaleHeight", s.rayleigh_scale_height);
    uniform3f(program, "uMieScattering", s.mie_scattering);
    uniform3f(program, "uMieAbsorption", s.mie_absorption);
    uniform1f(program, "uMieScaleHeight", s.mie_scale_height);
    uniform1f(program, "uMieG", s.mie_g);
    uniform3f(program, "uOzoneAbsorption", s.ozone_absorption);
    uniform1f(program, "uOzoneCenter", s.ozone_center);
    uniform1f(program, "uOzoneWidth", s.ozone_width);
    uniform3f(program, "uGroundAlbedo", s.ground_albedo);
}

void bind_input(gl::GLuint program, const char* sampler, gl::GLint unit, gl::GLuint texture) {
    const gl::Api& g = gl::api();
    g.glActiveTexture(gl::TEXTURE0 + static_cast<gl::GLenum>(unit));
    g.glBindTexture(gl::TEXTURE_2D, texture);
    uniform1i(program, sampler, unit);
}

}  // namespace

struct cx_atmosphere {
    cx_atmosphere_settings settings{};
    cx_atmosphere_settings built{};
    bool has_built = false;
    float view_height = 0.0f;

    FullscreenTriangle quad;
    ColorTarget transmittance;
    ColorTarget multi_scatter;
    ColorTarget sun_sky_view;
    ColorTarget moon_sky_view;
    gl::GLuint transmittance_program = 0;
    gl::GLuint multi_scatter_program = 0;
    gl::GLuint sky_view_program = 0;

    // What cx_atmosphere_bind replaced.
    mason::SplitGuard guard;
    bool bound = false;
    gl::GLint bound_first_unit = 0;
    gl::GLint saved_active_unit = 0;
    gl::GLint saved_textures[3] = {0, 0, 0};

    void release() {
        const gl::Api& g = gl::api();
        if (transmittance_program != 0) g.glDeleteProgram(transmittance_program);
        if (multi_scatter_program != 0) g.glDeleteProgram(multi_scatter_program);
        if (sky_view_program != 0) g.glDeleteProgram(sky_view_program);
        transmittance_program = multi_scatter_program = sky_view_program = 0;
        transmittance.destroy();
        multi_scatter.destroy();
        sun_sky_view.destroy();
        moon_sky_view.destroy();
        quad.destroy();
    }

    void draw_transmittance() {
        transmittance.bind();
        gl::api().glUseProgram(transmittance_program);
        apply_settings(transmittance_program, settings);
        quad.draw();
    }

    void draw_multi_scatter() {
        multi_scatter.bind();
        gl::api().glUseProgram(multi_scatter_program);
        apply_settings(multi_scatter_program, settings);
        bind_input(multi_scatter_program, "uTransmittanceLut", kInputUnit, transmittance.texture);
        quad.draw();
    }

    void draw_sky_view(const ColorTarget& target, float light_zenith_cos) {
        target.bind();
        gl::api().glUseProgram(sky_view_program);
        apply_settings(sky_view_program, settings);
        uniform1f(sky_view_program, "uViewHeight", view_height);
        uniform1f(sky_view_program, "uLightZenithCos", light_zenith_cos);
        bind_input(sky_view_program, "uTransmittanceLut", kInputUnit, transmittance.texture);
        bind_input(sky_view_program, "uMultiScatterLut", kInputUnit + 1, multi_scatter.texture);
        quad.draw();
    }
};

extern "C" {

int32_t cx_atmosphere_settings_earth(cx_atmosphere_settings* out) {
    clear_error();
    if (out == nullptr) {
        set_error("no settings to fill");
        return CX_ERR_ARG;
    }
    *out = cx_atmosphere_settings{
        6360.0f, 6460.0f,
        {5.802e-3f, 13.558e-3f, 33.1e-3f}, 8.0f,
        {3.996e-3f, 3.996e-3f, 3.996e-3f}, {4.4e-3f, 4.4e-3f, 4.4e-3f}, 1.2f, 0.8f,
        {0.650e-3f, 1.881e-3f, 0.085e-3f}, 25.0f, 30.0f,
        {0.3f, 0.3f, 0.3f}};
    return CX_OK;
}

cx_atmosphere* cx_atmosphere_create(const char* fullscreen_vert, const char* transmittance_frag,
                                    const char* multiscatter_frag, const char* skyview_frag) {
    clear_error();
    if (fullscreen_vert == nullptr || transmittance_frag == nullptr || multiscatter_frag == nullptr
        || skyview_frag == nullptr) {
        set_error("a shader source is missing");
        return nullptr;
    }
    if (!require_gl()) return nullptr;
    cx_atmosphere* a = new (std::nothrow) cx_atmosphere();
    if (a == nullptr) {
        set_error("out of memory");
        return nullptr;
    }
    cx_atmosphere_settings_earth(&a->settings);
    const mason::StateGuard guard("atmosphere create");
    // Field order of the Java object: the triangle, the four targets, then the three programs.
    bool ok = a->quad.create()
              && a->transmittance.create(CX_TRANSMITTANCE_WIDTH, CX_TRANSMITTANCE_HEIGHT, gl::RGBA32F)
              && a->multi_scatter.create(CX_MULTISCATTER_SIZE, CX_MULTISCATTER_SIZE, gl::RGBA32F)
              && a->sun_sky_view.create(CX_SKYVIEW_WIDTH, CX_SKYVIEW_HEIGHT, gl::RGBA32F)
              && a->moon_sky_view.create(CX_SKYVIEW_WIDTH, CX_SKYVIEW_HEIGHT, gl::RGBA32F);
    if (ok) {
        a->transmittance_program = link_program(fullscreen_vert, transmittance_frag, "transmittance_lut");
        ok = a->transmittance_program != 0;
    }
    if (ok) {
        a->multi_scatter_program = link_program(fullscreen_vert, multiscatter_frag, "multiscatter_lut");
        ok = a->multi_scatter_program != 0;
    }
    if (ok) {
        a->sky_view_program = link_program(fullscreen_vert, skyview_frag, "skyview_lut");
        ok = a->sky_view_program != 0;
    }
    if (!ok) {
        a->release();
        delete a;
        return nullptr;
    }
    return a;
}

int32_t cx_atmosphere_set_settings(cx_atmosphere* a, const cx_atmosphere_settings* settings) {
    clear_error();
    if (a == nullptr || settings == nullptr) {
        set_error("null atmosphere or settings");
        return CX_ERR_ARG;
    }
    if (!valid(*settings)) {
        set_error("atmosphere radii must satisfy 0 < bottom_radius < top_radius");
        return CX_ERR_ARG;
    }
    a->settings = *settings;
    return CX_OK;
}

int32_t cx_atmosphere_get_settings(const cx_atmosphere* a, cx_atmosphere_settings* out) {
    clear_error();
    if (a == nullptr || out == nullptr) {
        set_error("null atmosphere or output");
        return CX_ERR_ARG;
    }
    *out = a->settings;
    return CX_OK;
}

int32_t cx_atmosphere_update(cx_atmosphere* a, float sun_dir_y, float moon_dir_y, float view_altitude_km) {
    clear_error();
    if (a == nullptr) {
        set_error("null atmosphere");
        return CX_ERR_ARG;
    }
    if (!require_gl()) return CX_ERR_GL;
    const mason::StateGuard guard("atmosphere update");
    const gl::Api& g = gl::api();
    a->view_height = a->settings.bottom_radius + std::fmax(view_altitude_km, 0.001f);

    gl::GLint draw_fbo = 0;
    gl::GLint read_fbo = 0;
    gl::GLint viewport[4] = {0, 0, 0, 0};
    g.glGetIntegerv(gl::DRAW_FRAMEBUFFER_BINDING, &draw_fbo);
    g.glGetIntegerv(gl::READ_FRAMEBUFFER_BINDING, &read_fbo);
    g.glGetIntegerv(gl::VIEWPORT, viewport);
    bool depth_test = g.glIsEnabled(gl::DEPTH_TEST) != 0;
    bool blend = g.glIsEnabled(gl::BLEND) != 0;
    bool cull = g.glIsEnabled(gl::CULL_FACE) != 0;
    gl::GLint program = 0;
    gl::GLint vertex_array = 0;
    gl::GLint active_unit = 0;
    gl::GLint input_texture = 0;
    gl::GLint input_unit1_texture = 0;
    g.glGetIntegerv(gl::CURRENT_PROGRAM, &program);
    g.glGetIntegerv(gl::VERTEX_ARRAY_BINDING, &vertex_array);
    g.glGetIntegerv(gl::ACTIVE_TEXTURE, &active_unit);
    g.glActiveTexture(gl::TEXTURE0 + static_cast<gl::GLenum>(kInputUnit));
    g.glGetIntegerv(gl::TEXTURE_BINDING_2D, &input_texture);
    g.glActiveTexture(gl::TEXTURE0 + static_cast<gl::GLenum>(kInputUnit + 1));
    g.glGetIntegerv(gl::TEXTURE_BINDING_2D, &input_unit1_texture);

    g.glDisable(gl::DEPTH_TEST);
    g.glDisable(gl::BLEND);
    g.glDisable(gl::CULL_FACE);

    if (!a->has_built || std::memcmp(&a->settings, &a->built, sizeof(cx_atmosphere_settings)) != 0) {
        a->draw_transmittance();
        a->draw_multi_scatter();
        a->built = a->settings;
        a->has_built = true;
    }
    a->draw_sky_view(a->sun_sky_view, sun_dir_y);
    a->draw_sky_view(a->moon_sky_view, moon_dir_y);

    g.glActiveTexture(gl::TEXTURE0 + static_cast<gl::GLenum>(kInputUnit + 1));
    g.glBindTexture(gl::TEXTURE_2D, static_cast<gl::GLuint>(input_unit1_texture));
    g.glActiveTexture(gl::TEXTURE0 + static_cast<gl::GLenum>(kInputUnit));
    g.glBindTexture(gl::TEXTURE_2D, static_cast<gl::GLuint>(input_texture));
    g.glActiveTexture(static_cast<gl::GLenum>(active_unit));
    g.glUseProgram(static_cast<gl::GLuint>(program));
    g.glBindVertexArray(static_cast<gl::GLuint>(vertex_array));
    g.glBindFramebuffer(gl::DRAW_FRAMEBUFFER, static_cast<gl::GLuint>(draw_fbo));
    g.glBindFramebuffer(gl::READ_FRAMEBUFFER, static_cast<gl::GLuint>(read_fbo));
    g.glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
    if (depth_test) g.glEnable(gl::DEPTH_TEST);
    if (blend) g.glEnable(gl::BLEND);
    if (cull) g.glEnable(gl::CULL_FACE);
    return CX_OK;
}

int32_t cx_atmosphere_textures(const cx_atmosphere* a, uint32_t out[4]) {
    clear_error();
    if (a == nullptr || out == nullptr) {
        set_error("null atmosphere or output");
        return CX_ERR_ARG;
    }
    out[0] = a->transmittance.texture;
    out[1] = a->sun_sky_view.texture;
    out[2] = a->moon_sky_view.texture;
    out[3] = a->multi_scatter.texture;
    return CX_OK;
}

float cx_atmosphere_view_height(const cx_atmosphere* a) { return a == nullptr ? 0.0f : a->view_height; }

int32_t cx_atmosphere_bind(cx_atmosphere* a, uint32_t program, int32_t first_unit) {
    clear_error();
    if (a == nullptr || program == 0 || first_unit < 0) {
        set_error("null atmosphere, program 0 or a negative texture unit");
        return CX_ERR_ARG;
    }
    if (!require_gl()) return CX_ERR_GL;
    // Only the three units and the active unit are the binding's: the host draws before it unbinds.
    a->guard
        .begin("atmosphere bind", 0,
               mason::kLeavesHostDraws | mason::kLeavesProgram | mason::kLeavesFramebuffers | mason::kLeavesViewport
                   | mason::kLeavesDepth | mason::kLeavesBlend | mason::kLeavesRaster)
        .checks_unit(first_unit)
        .checks_unit(first_unit + 1)
        .checks_unit(first_unit + 2);
    const gl::Api& g = gl::api();
    apply_settings(program, a->settings);
    uniform1f(program, "viewHeight", a->view_height);
    uniform1i(program, "transmittanceLut", first_unit);
    uniform1i(program, "sunSkyView", first_unit + 1);
    uniform1i(program, "moonSkyView", first_unit + 2);
    const gl::GLuint textures[3] = {a->transmittance.texture, a->sun_sky_view.texture, a->moon_sky_view.texture};
    g.glGetIntegerv(gl::ACTIVE_TEXTURE, &a->saved_active_unit);
    for (int i = 0; i < 3; i++) {
        g.glActiveTexture(gl::TEXTURE0 + static_cast<gl::GLenum>(first_unit + i));
        g.glGetIntegerv(gl::TEXTURE_BINDING_2D, &a->saved_textures[i]);
        g.glBindTexture(gl::TEXTURE_2D, textures[i]);
    }
    a->bound = true;
    a->bound_first_unit = first_unit;
    return CX_OK;
}

int32_t cx_atmosphere_unbind(cx_atmosphere* a) {
    clear_error();
    if (a == nullptr) {
        set_error("null atmosphere");
        return CX_ERR_ARG;
    }
    if (!a->bound) return CX_OK;
    if (!require_gl()) return CX_ERR_GL;
    const gl::Api& g = gl::api();
    for (int i = 0; i < 3; i++) {
        g.glActiveTexture(gl::TEXTURE0 + static_cast<gl::GLenum>(a->bound_first_unit + i));
        g.glBindTexture(gl::TEXTURE_2D, static_cast<gl::GLuint>(a->saved_textures[i]));
    }
    g.glActiveTexture(static_cast<gl::GLenum>(a->saved_active_unit));
    a->guard.end();
    a->bound = false;
    return CX_OK;
}

void cx_atmosphere_destroy(cx_atmosphere* a) {
    if (a == nullptr) return;
    if (gl::loaded()) a->release();
    delete a;
}

}  // extern "C"
