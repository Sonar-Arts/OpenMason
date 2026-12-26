// Mason atmosphere (matm_fog): the MasonFog uniform block's buffer and the ground fog's texture. One small
// buffer, written at most once a frame, read by every program that includes /shaders/atmosphere/fog.glsl: the
// fog's uniforms are not set per program. The texture is a streamed map (mason/volume_inputs.h) following the
// host's matm_fog_map.

#include "atmosphere_internal.hpp"

#include "../render/gl_api.hpp"
#include "../render/gl_guard.hpp"
#include "mason/volume_inputs.h"

#include <cstring>
#include <new>

using namespace cenda;
using namespace mason::atmosphere;

struct matm_fog {
    gl::GLuint buffer = 0;
    gl::GLuint binding = 0;
    matm_fog_settings settings{};
    float uploaded[MATM_FOG_BLOCK_FLOATS] = {};
    int64_t uploads = 0;

    mvi_map* ground = nullptr;
    int32_t ground_cells = 0;
    uint64_t ground_contents = 0;  // the matm_fog_map contents it holds, 0 = none
    int64_t ground_x = 0, ground_z = 0;
};

namespace {

constexpr int kMaxBinding = 35;  // GL 3.3 guarantees 36 uniform-buffer binding points

bool require_gl() {
    if (gl::loaded()) return true;
    set_error("GL is not loaded: call cx_gl_load with the context current first");
    return false;
}

// "No fog": what an all-zero frame packs to, but with the exposure a shader may divide by.
void neutral_block(const matm_fog_settings& settings, float out[MATM_FOG_BLOCK_FLOATS]) {
    matm_fog_frame frame{};
    frame.exposure = 1.0f;
    frame.aureole_width = 1.0f;
    frame.sun_direction[1] = 1.0f;
    pack_fog_block(settings, frame, nullptr, out);
}

void upload(matm_fog* fog, const float block[MATM_FOG_BLOCK_FLOATS]) {
    const gl::Api& g = gl::api();
    gl::GLint previous = 0;
    g.glGetIntegerv(gl::UNIFORM_BUFFER_BINDING, &previous);
    g.glBindBuffer(gl::UNIFORM_BUFFER, fog->buffer);
    g.glBufferSubData(gl::UNIFORM_BUFFER, 0, static_cast<gl::GLsizeiptr>(sizeof(fog->uploaded)), block);
    g.glBindBuffer(gl::UNIFORM_BUFFER, static_cast<gl::GLuint>(previous));
    std::memcpy(fog->uploaded, block, sizeof(fog->uploaded));
    fog->uploads++;
}

// Brings the texture up to `map` and leaves it bound on its unit.
int32_t bind_ground(matm_fog* fog, const matm_fog_map& map) {
    const GroundMap want = ground_map(map);
    if (fog->ground != nullptr && fog->ground_cells != want.cells) {
        mvi_map_destroy(fog->ground);
        fog->ground = nullptr;
    }
    if (fog->ground == nullptr) {
        mvi_map_desc desc{};
        desc.width = desc.height = want.cells;
        desc.texture_count = 1;
        desc.formats[0] = MVI_RG16F;
        fog->ground = mvi_map_create(&desc);
        fog->ground_cells = want.cells;
        fog->ground_contents = 0;
    }
    if (fog->ground == nullptr) {
        set_error(std::string("the ground fog's texture: ") + mvi_last_error());
        return MATM_ERR_GL;
    }
    if (fog->ground_contents != want.contents || fog->ground_x != want.x || fog->ground_z != want.z) {
        mvi_fill fills[MVI_MAP_FILLS];
        const int32_t count = mvi_map_move(fog->ground, want.x, want.z, fog->ground_contents != want.contents ? 1 : 0, fills);
        for (int32_t i = 0; i < count; i++) {
            const mvi_fill& f = fills[i];
            ground_texels(map, f.x, f.z, f.width, f.height, static_cast<float*>(f.data[0]));
        }
        if (count < 0 || mvi_map_upload(fog->ground) != MVI_OK) {
            set_error(std::string("the ground fog's texture: ") + mvi_last_error());
            fog->ground_contents = 0;
            return MATM_ERR_GL;
        }
        fog->ground_contents = want.contents;
        fog->ground_x = want.x;
        fog->ground_z = want.z;
    }
    uint32_t texture[MVI_MAP_TEXTURES] = {};
    mvi_map_textures(fog->ground, texture);
    const gl::Api& g = gl::api();
    gl::GLint active = 0;
    g.glGetIntegerv(gl::ACTIVE_TEXTURE, &active);
    g.glActiveTexture(gl::TEXTURE0 + MATM_FOG_MAP_UNIT);
    g.glBindTexture(gl::TEXTURE_2D, texture[0]);
    g.glActiveTexture(static_cast<gl::GLenum>(active));
    return MATM_OK;
}

}  // namespace

extern "C" {

matm_fog* matm_fog_create(int32_t binding) {
    clear_error();
    if (binding < 0 || binding > kMaxBinding) {
        bad("binding must be 0.." + std::to_string(kMaxBinding));
        return nullptr;
    }
    if (!require_gl()) return nullptr;
    matm_fog* fog = new (std::nothrow) matm_fog();
    if (fog == nullptr) {
        set_error("out of memory");
        return nullptr;
    }
    matm_fog_settings_default(&fog->settings);
    fog->binding = static_cast<gl::GLuint>(binding);
    mason::StateGuard guard("fog create");
    guard.leaves_uniform_buffer(fog->binding);
    const gl::Api& g = gl::api();
    g.glGenBuffers(1, &fog->buffer);
    if (fog->buffer == 0) {
        set_error("glGenBuffers failed");
        delete fog;
        return nullptr;
    }
    float block[MATM_FOG_BLOCK_FLOATS];
    neutral_block(fog->settings, block);
    gl::GLint previous = 0;
    g.glGetIntegerv(gl::UNIFORM_BUFFER_BINDING, &previous);
    g.glBindBuffer(gl::UNIFORM_BUFFER, fog->buffer);
    g.glBufferData(gl::UNIFORM_BUFFER, static_cast<gl::GLsizeiptr>(sizeof(block)), block, gl::DYNAMIC_DRAW);
    g.glBindBuffer(gl::UNIFORM_BUFFER, static_cast<gl::GLuint>(previous));
    g.glBindBufferBase(gl::UNIFORM_BUFFER, fog->binding, fog->buffer);
    g.glBindBuffer(gl::UNIFORM_BUFFER, static_cast<gl::GLuint>(previous));
    std::memcpy(fog->uploaded, block, sizeof(block));
    return fog;
}

int32_t matm_fog_set_settings(matm_fog* fog, const matm_fog_settings* settings) {
    clear_error();
    if (fog == nullptr) return bad("null fog");
    if (int32_t r = check_fog_settings(settings); r != MATM_OK) return r;
    fog->settings = *settings;
    return MATM_OK;
}

int32_t matm_fog_get_settings(const matm_fog* fog, matm_fog_settings* out) {
    clear_error();
    if (fog == nullptr || out == nullptr) return bad("null argument");
    *out = fog->settings;
    return MATM_OK;
}

int32_t matm_fog_update(matm_fog* fog, const matm_fog_frame* frame, const matm_fog_map* map) {
    clear_error();
    if (fog == nullptr) return bad("null fog");
    if (int32_t r = check_fog_frame(frame); r != MATM_OK) return r;
    if (!require_gl()) return MATM_ERR_GL;
    mason::StateGuard guard("fog update");
    guard.leaves_uniform_buffer(fog->binding).leaves_unit(MATM_FOG_MAP_UNIT);
    float block[MATM_FOG_BLOCK_FLOATS];
    pack_fog_block(fog->settings, *frame, map, block);
    if (row(block, kRowGround)[3] > 0.0f) {
        if (int32_t r = bind_ground(fog, *map); r != MATM_OK) return r;
    }
    if (std::memcmp(block, fog->uploaded, sizeof(block)) != 0) upload(fog, block);
    // Another owner of the binding point (or a context reset of it) must not leave programs reading
    // someone else's buffer: binding is one cheap call.
    const gl::Api& g = gl::api();
    gl::GLint previous = 0;
    g.glGetIntegerv(gl::UNIFORM_BUFFER_BINDING, &previous);
    g.glBindBufferBase(gl::UNIFORM_BUFFER, fog->binding, fog->buffer);
    g.glBindBuffer(gl::UNIFORM_BUFFER, static_cast<gl::GLuint>(previous));
    return MATM_OK;
}

int32_t matm_fog_attach(const matm_fog* fog, uint32_t program) {
    clear_error();
    if (fog == nullptr) return bad("null fog");
    if (program == 0) return bad("no program");
    if (!require_gl()) return MATM_ERR_GL;
    const gl::Api& g = gl::api();
    gl::GLuint index = g.glGetUniformBlockIndex(program, "MasonFog");
    if (index != gl::INVALID_INDEX) g.glUniformBlockBinding(program, index, fog->binding);
    gl::GLint sampler = g.glGetUniformLocation(program, "masonFogMap");
    if (sampler >= 0) {
        gl::GLint previous = 0;
        g.glGetIntegerv(gl::CURRENT_PROGRAM, &previous);
        g.glUseProgram(program);
        g.glUniform1i(sampler, MATM_FOG_MAP_UNIT);
        g.glUseProgram(static_cast<gl::GLuint>(previous));
    }
    return MATM_OK;
}

uint32_t matm_fog_buffer(const matm_fog* fog) { return fog == nullptr ? 0 : fog->buffer; }

int64_t matm_fog_uploads(const matm_fog* fog) { return fog == nullptr ? 0 : fog->uploads; }

void matm_fog_destroy(matm_fog* fog) {
    if (fog == nullptr) return;
    if (gl::loaded() && fog->buffer != 0) gl::api().glDeleteBuffers(1, &fog->buffer);
    mvi_map_destroy(fog->ground);
    delete fog;
}

}  // extern "C"
