// The sky dome (mason/sky.h): one cube round the eye, shaded per pixel by sky.frag from the sky state and the atmosphere's
// tables (render/atmosphere.cpp).

#include "mason/sky.h"

#include "../render/gl_api.hpp"
#include "../render/gl_guard.hpp"
#include "../render/gl_util.hpp"

#include "cenda/render.h"

#include <omformat/image.hpp>

#include <array>
#include <cstddef>
#include <exception>
#include <memory>
#include <span>
#include <string>

using namespace cenda;

static_assert(sizeof(msk_frame) == 496);
static_assert(offsetof(msk_frame, sky) == 80 && offsetof(msk_frame, projection) == 336 && offsetof(msk_frame, eye) == 464);

namespace {

thread_local std::string t_error;

int32_t fail(int32_t code, const std::string& why) {
    t_error = why;
    return code;
}

constexpr gl::GLint kMoonUnit = 0;
constexpr gl::GLint kAtmosphereUnit = 1;  // the first of three

constexpr float kCube[] = {-1, -1, -1, 1, -1, -1, 1, 1, -1, -1, 1, -1, -1, -1, 1, 1, -1, 1, 1, 1, 1, -1, 1, 1};
constexpr unsigned kFaces[] = {0, 1, 2, 2, 3, 0, 4, 5, 6, 6, 7, 4, 7, 3, 0, 0, 4, 7,
                               1, 5, 6, 6, 2, 1, 3, 2, 6, 6, 7, 3, 0, 1, 5, 5, 4, 0};
constexpr gl::GLsizei kIndices = 36;
static_assert(sizeof(kFaces) == kIndices * sizeof(unsigned));

// The program's uniforms, but for the atmosphere's (cx_atmosphere_bind).
struct Uniforms {
    gl::GLint projection, view, eye, sun, moon, moon_light, zenith, daylight, sea_horizon, pole, sky_angle, time, exposure,
        tone_mapper, painted, horizon, sunset, sunset_coverage, sun_glow, sun_color, earth_shadow, earth_shadow_height,
        twilight_band, aerosol, aureole, moon_texture;
};

struct Name {
    const char* name;
    gl::GLint Uniforms::*at;
};

constexpr Name kNames[] = {{"projectionMatrix", &Uniforms::projection},
                           {"viewMatrix", &Uniforms::view},
                           {"cameraPosition", &Uniforms::eye},
                           {"sunDirection", &Uniforms::sun},
                           {"moonDirection", &Uniforms::moon},
                           {"moonLight", &Uniforms::moon_light},
                           {"zenithColor", &Uniforms::zenith},
                           {"daylight", &Uniforms::daylight},
                           {"seaHorizon", &Uniforms::sea_horizon},
                           {"celestialPole", &Uniforms::pole},
                           {"skyAngle", &Uniforms::sky_angle},
                           {"time", &Uniforms::time},
                           {"exposure", &Uniforms::exposure},
                           {"toneMapper", &Uniforms::tone_mapper},
                           {"paintedSky", &Uniforms::painted},
                           {"horizonColor", &Uniforms::horizon},
                           {"sunsetColor", &Uniforms::sunset},
                           {"sunsetCoverage", &Uniforms::sunset_coverage},
                           {"sunGlow", &Uniforms::sun_glow},
                           {"sunColor", &Uniforms::sun_color},
                           {"earthShadowColor", &Uniforms::earth_shadow},
                           {"earthShadowHeight", &Uniforms::earth_shadow_height},
                           {"twilightBand", &Uniforms::twilight_band},
                           {"aerosol", &Uniforms::aerosol},
                           {"aureole", &Uniforms::aureole},
                           {"moonTexture", &Uniforms::moon_texture}};

void toggle(gl::GLenum what, bool on) {
    if (on) gl::api().glEnable(what);
    else gl::api().glDisable(what);
}

void set3(gl::GLint at, const float v[3]) { gl::api().glUniform3f(at, v[0], v[1], v[2]); }

}  // namespace

struct msk_sky {
    gl::GLuint program = 0, vertex_array = 0, vertices = 0, indices = 0, moon = 0;
    Uniforms at{};
    cx_atmosphere* atmosphere = nullptr;

    msk_sky() = default;
    msk_sky(const msk_sky&) = delete;
    msk_sky& operator=(const msk_sky&) = delete;
    ~msk_sky() {
        cx_atmosphere_destroy(atmosphere);
        if (!gl::loaded()) return;
        const gl::Api& g = gl::api();
        if (program != 0) g.glDeleteProgram(program);
        if (vertex_array != 0) g.glDeleteVertexArrays(1, &vertex_array);
        if (vertices != 0) g.glDeleteBuffers(1, &vertices);
        if (indices != 0) g.glDeleteBuffers(1, &indices);
        if (moon != 0) g.glDeleteTextures(1, &moon);
    }

    void create_cube() {
        const gl::Api& g = gl::api();
        gl::GLint array = 0;
        gl::GLint buffer = 0;
        g.glGetIntegerv(gl::VERTEX_ARRAY_BINDING, &array);
        g.glGetIntegerv(gl::ARRAY_BUFFER_BINDING, &buffer);
        g.glGenVertexArrays(1, &vertex_array);
        g.glBindVertexArray(vertex_array);
        g.glGenBuffers(1, &vertices);
        g.glBindBuffer(gl::ARRAY_BUFFER, vertices);
        g.glBufferData(gl::ARRAY_BUFFER, static_cast<gl::GLsizeiptr>(sizeof kCube), kCube, gl::STATIC_DRAW);
        g.glGenBuffers(1, &indices);
        g.glBindBuffer(gl::ELEMENT_ARRAY_BUFFER, indices);
        g.glBufferData(gl::ELEMENT_ARRAY_BUFFER, static_cast<gl::GLsizeiptr>(sizeof kFaces), kFaces, gl::STATIC_DRAW);
        g.glVertexAttribPointer(0, 3, gl::FLOAT, gl::FALSE_, static_cast<gl::GLsizei>(3 * sizeof(float)), nullptr);
        g.glEnableVertexAttribArray(0);
        g.glBindVertexArray(static_cast<gl::GLuint>(array));
        g.glBindBuffer(gl::ARRAY_BUFFER, static_cast<gl::GLuint>(buffer));
    }

    // Pixel art, sampled texel by texel.
    bool upload_moon(const uint8_t* png, int64_t size) {
        omformat::RgbaImage image;
        if (!omformat::decode_image({reinterpret_cast<const std::byte*>(png), static_cast<size_t>(size)}, image)) return false;
        const gl::Api& g = gl::api();
        const render::TextureScope scope(gl::TEXTURE_2D);
        g.glGenTextures(1, &moon);
        g.glBindTexture(gl::TEXTURE_2D, moon);
        g.glTexImage2D(gl::TEXTURE_2D, 0, static_cast<gl::GLint>(gl::RGBA8), image.width, image.height, 0, gl::RGBA,
                       gl::UNSIGNED_BYTE, image.pixels.data());
        for (const gl::GLenum filter : {gl::TEXTURE_MIN_FILTER, gl::TEXTURE_MAG_FILTER}) {
            g.glTexParameteri(gl::TEXTURE_2D, filter, static_cast<gl::GLint>(gl::NEAREST));
        }
        for (const gl::GLenum side : {gl::TEXTURE_WRAP_S, gl::TEXTURE_WRAP_T}) {
            g.glTexParameteri(gl::TEXTURE_2D, side, static_cast<gl::GLint>(gl::REPEAT));
        }
        return true;
    }

    void set_uniforms(const msk_frame& f) const {
        const gl::Api& g = gl::api();
        const matm_sky_state& s = f.sky;
        g.glUniformMatrix4fv(at.projection, 1, gl::FALSE_, f.projection);
        g.glUniformMatrix4fv(at.view, 1, gl::FALSE_, f.view);
        set3(at.eye, f.eye);
        set3(at.sun, s.sun_direction);
        set3(at.moon, s.moon_direction);
        g.glUniform1f(at.moon_light, s.moon_light);
        set3(at.zenith, s.clear_zenith);
        g.glUniform1f(at.daylight, s.daylight);
        g.glUniform1f(at.sea_horizon, s.sea_horizon);
        set3(at.pole, f.celestial.pole);
        g.glUniform1f(at.sky_angle, f.celestial.sky_angle);
        g.glUniform1f(at.time, f.time);
        g.glUniform1f(at.exposure, s.exposure);
        g.glUniform1i(at.tone_mapper, f.tone_mapper);
        g.glUniform1f(at.painted, s.painted);
        set3(at.horizon, s.clear_horizon);
        set3(at.sunset, s.sunset_color);
        g.glUniform1f(at.sunset_coverage, s.sunset_coverage);
        set3(at.sun_glow, s.sun_glow);
        set3(at.sun_color, s.sun_color);
        set3(at.earth_shadow, s.earth_shadow);
        g.glUniform1f(at.earth_shadow_height, s.earth_shadow_height);
        g.glUniform1f(at.twilight_band, s.twilight_band);
        g.glUniform1f(at.aerosol, s.aerosol);
        g.glUniform1f(at.aureole, f.aureole);
        g.glUniform1i(at.moon_texture, kMoonUnit);
    }
};

extern "C" {

int32_t msk_abi_version(void) { return MSK_ABI_VERSION; }

const char* msk_last_error(void) { return t_error.c_str(); }

msk_sky* msk_create(const msk_sources* src) {
    t_error.clear();
    if (src == nullptr || src->vertex == nullptr || src->fragment == nullptr || src->fullscreen_vertex == nullptr
        || src->transmittance == nullptr || src->multi_scatter == nullptr || src->sky_view == nullptr || src->moon == nullptr
        || src->moon_size <= 0) {
        t_error = "a shader source or the moon is missing";
        return nullptr;
    }
    if (!render::require_gl()) {
        t_error = render::last_error();
        return nullptr;
    }
    try {
        const mason::StateGuard guard("sky create");
        auto sky = std::make_unique<msk_sky>();
        sky->create_cube();
        sky->program = render::link_program(src->vertex, src->fragment, "sky");
        if (sky->program == 0) {
            t_error = render::last_error();
            return nullptr;
        }
        for (const Name& uniform : kNames) {
            sky->at.*uniform.at = gl::api().glGetUniformLocation(sky->program, uniform.name);
            if (sky->at.*uniform.at < 0) {
                t_error = std::string("the sky shaders have no uniform ") + uniform.name;
                return nullptr;
            }
        }
        if (!sky->upload_moon(src->moon, src->moon_size)) {
            t_error = "the moon is no PNG or JPEG image, or a broken one";
            return nullptr;
        }
        sky->atmosphere = cx_atmosphere_create(src->fullscreen_vertex, src->transmittance, src->multi_scatter, src->sky_view);
        if (sky->atmosphere == nullptr) {
            t_error = render::last_error();
            return nullptr;
        }
        return sky.release();
    } catch (const std::exception& e) {  // only memory runs out in here
        t_error = e.what();
        return nullptr;
    }
}

void msk_destroy(msk_sky* sky) { delete sky; }

int32_t msk_draw(msk_sky* sky, const msk_frame* frame) {
    t_error.clear();
    if (sky == nullptr || frame == nullptr) return fail(MSK_ERR_ARG, "null sky or frame");
    if (!render::require_gl()) return fail(MSK_ERR_GL, render::last_error());
    if (cx_atmosphere_update(sky->atmosphere, frame->sky.sun_direction[1], frame->sky.moon_direction[1], frame->view_altitude)
        != CX_OK) {
        return fail(MSK_ERR_GL, render::last_error());
    }
    const mason::StateGuard guard("sky", mason::kResetsProgram | mason::kResetsVertexArray);
    const gl::Api& g = gl::api();
    const bool depth_test = g.glIsEnabled(gl::DEPTH_TEST) != 0;
    const bool cull = g.glIsEnabled(gl::CULL_FACE) != 0;
    const bool blend = g.glIsEnabled(gl::BLEND) != 0;
    gl::GLboolean depth_writes = gl::TRUE_;
    gl::GLint depth_func = 0;
    g.glGetBooleanv(gl::DEPTH_WRITEMASK, &depth_writes);
    g.glGetIntegerv(gl::DEPTH_FUNC, &depth_func);
    g.glEnable(gl::DEPTH_TEST);
    g.glDepthFunc(gl::LEQUAL);
    g.glDisable(gl::CULL_FACE);
    g.glDisable(gl::BLEND);
    // The cleared 1.0 already says "sky". The vertex stage's xyww rounds some of the dome to just under it, and passes that
    // read the scene's depth would take those pixels for a surface at the far plane.
    g.glDepthMask(gl::FALSE_);

    g.glUseProgram(sky->program);
    sky->set_uniforms(*frame);
    gl::GLint unit = 0;
    gl::GLint texture = 0;
    g.glGetIntegerv(gl::ACTIVE_TEXTURE, &unit);
    g.glActiveTexture(gl::TEXTURE0 + kMoonUnit);
    g.glGetIntegerv(gl::TEXTURE_BINDING_2D, &texture);
    g.glBindTexture(gl::TEXTURE_2D, sky->moon);
    cx_atmosphere_bind(sky->atmosphere, sky->program, kAtmosphereUnit);
    g.glBindVertexArray(sky->vertex_array);
    g.glDrawElements(gl::TRIANGLES, kIndices, gl::UNSIGNED_INT, nullptr);
    g.glBindVertexArray(0);
    cx_atmosphere_unbind(sky->atmosphere);
    g.glActiveTexture(gl::TEXTURE0 + kMoonUnit);
    g.glBindTexture(gl::TEXTURE_2D, static_cast<gl::GLuint>(texture));
    g.glActiveTexture(static_cast<gl::GLenum>(unit));
    g.glUseProgram(0);

    toggle(gl::DEPTH_TEST, depth_test);
    toggle(gl::CULL_FACE, cull);
    toggle(gl::BLEND, blend);
    g.glDepthMask(depth_writes);
    g.glDepthFunc(static_cast<gl::GLenum>(depth_func));
    return MSK_OK;
}

}  // extern "C"
