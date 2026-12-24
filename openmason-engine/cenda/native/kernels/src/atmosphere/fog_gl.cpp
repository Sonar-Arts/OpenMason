// Mason atmosphere (matm_fog): the MasonFog uniform block's buffer. One small buffer, written at
// most once a frame, read by every program that includes /shaders/atmosphere/fog.glsl: the fog's
// uniforms are not set per program.

#include "atmosphere_internal.hpp"

#include "../render/gl_api.hpp"
#include "../render/gl_guard.hpp"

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
    pack_fog_block(settings, frame, out);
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

int32_t matm_fog_update(matm_fog* fog, const matm_fog_frame* frame) {
    clear_error();
    if (fog == nullptr) return bad("null fog");
    if (int32_t r = check_fog_frame(frame); r != MATM_OK) return r;
    if (!require_gl()) return MATM_ERR_GL;
    mason::StateGuard guard("fog update");
    guard.leaves_uniform_buffer(fog->binding);
    float block[MATM_FOG_BLOCK_FLOATS];
    pack_fog_block(fog->settings, *frame, block);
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
    return MATM_OK;
}

uint32_t matm_fog_buffer(const matm_fog* fog) { return fog == nullptr ? 0 : fog->buffer; }

int64_t matm_fog_uploads(const matm_fog* fog) { return fog == nullptr ? 0 : fog->uploads; }

void matm_fog_destroy(matm_fog* fog) {
    if (fog == nullptr) return;
    if (gl::loaded() && fog->buffer != 0) gl::api().glDeleteBuffers(1, &fog->buffer);
    delete fog;
}

}  // extern "C"
