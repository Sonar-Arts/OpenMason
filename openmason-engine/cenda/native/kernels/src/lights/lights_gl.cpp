// Mason lights (mlt_lights): the MasonLights uniform block's buffers. One buffer written at
// most once a frame (plus the 16-byte header when the shadow / bounce flags change) and an empty
// one for draws outside the world; every program that includes /shaders/lighting/point_lights.glsl
// reads whichever is bound to the binding point.

#include "lights_internal.hpp"

#include "../render/gl_api.hpp"
#include "../render/gl_guard.hpp"

#include <cstring>
#include <new>

using namespace cenda;
using namespace mason::lights;

struct mlt_lights {
    gl::GLuint buffer = 0;
    gl::GLuint empty = 0;
    gl::GLuint binding = 0;
    int32_t shadows = 0;
    int32_t indirect = 0;
    float uploaded[MLT_BLOCK_FLOATS] = {};
    int64_t uploads = 0;
};

namespace mason::lights {

bool require_gl() {
    if (gl::loaded()) return true;
    set_error("GL is not loaded: call cx_gl_load with the context current first");
    return false;
}

}  // namespace mason::lights

namespace {

constexpr gl::GLenum kMaxUniformBlockSize = 0x8A30;  // GL_MAX_UNIFORM_BLOCK_SIZE
constexpr int kMaxBinding = 35;  // GL 3.3 guarantees 36 uniform-buffer binding points

// Writes `bytes` at `offset` of `buffer`, keeping the host's UNIFORM_BUFFER binding.
void write(gl::GLuint buffer, size_t offset, size_t bytes, const void* data) {
    const gl::Api& g = gl::api();
    gl::GLint previous = 0;
    g.glGetIntegerv(gl::UNIFORM_BUFFER_BINDING, &previous);
    g.glBindBuffer(gl::UNIFORM_BUFFER, buffer);
    g.glBufferSubData(gl::UNIFORM_BUFFER, static_cast<gl::GLsizeiptr>(offset), static_cast<gl::GLsizeiptr>(bytes),
                      data);
    g.glBindBuffer(gl::UNIFORM_BUFFER, static_cast<gl::GLuint>(previous));
}

gl::GLuint make_buffer(const float* block) {
    const gl::Api& g = gl::api();
    gl::GLuint buffer = 0;
    g.glGenBuffers(1, &buffer);
    if (buffer == 0) return 0;
    gl::GLint previous = 0;
    g.glGetIntegerv(gl::UNIFORM_BUFFER_BINDING, &previous);
    g.glBindBuffer(gl::UNIFORM_BUFFER, buffer);
    g.glBufferData(gl::UNIFORM_BUFFER, static_cast<gl::GLsizeiptr>(sizeof(float) * MLT_BLOCK_FLOATS), block,
                   gl::DYNAMIC_DRAW);
    g.glBindBuffer(gl::UNIFORM_BUFFER, static_cast<gl::GLuint>(previous));
    return buffer;
}

void bind_point(const mlt_lights* lights, gl::GLuint buffer) {
    const gl::Api& g = gl::api();
    gl::GLint previous = 0;
    g.glGetIntegerv(gl::UNIFORM_BUFFER_BINDING, &previous);
    g.glBindBufferBase(gl::UNIFORM_BUFFER, lights->binding, buffer);
    g.glBindBuffer(gl::UNIFORM_BUFFER, static_cast<gl::GLuint>(previous));
}

// No lights: counts 0, flags off, but a valid soft cap and ambient range (a shader may divide by them).
void empty_block(float out[MLT_BLOCK_FLOATS]) {
    std::memset(out, 0, sizeof(float) * MLT_BLOCK_FLOATS);
    float* look = out + kRowLook * 4;
    look[0] = 1.0f;
    look[1] = 0.0f;
    look[2] = 1.0f;
}

}  // namespace

extern "C" {

mlt_lights* mlt_lights_create(int32_t binding) {
    clear_error();
    if (binding < 0 || binding > kMaxBinding) {
        bad("binding must be 0.." + std::to_string(kMaxBinding));
        return nullptr;
    }
    if (!require_gl()) return nullptr;
    gl::GLint block_limit = 0;
    gl::api().glGetIntegerv(kMaxUniformBlockSize, &block_limit);
    if (static_cast<size_t>(block_limit) < sizeof(float) * MLT_BLOCK_FLOATS) {
        set_error("the light block needs " + std::to_string(sizeof(float) * MLT_BLOCK_FLOATS) +
                  " bytes; this driver's GL_MAX_UNIFORM_BLOCK_SIZE is " + std::to_string(block_limit));
        return nullptr;
    }
    mlt_lights* lights = new (std::nothrow) mlt_lights();
    if (lights == nullptr) {
        set_error("out of memory");
        return nullptr;
    }
    lights->binding = static_cast<gl::GLuint>(binding);
    mason::StateGuard guard("lights create");
    guard.leaves_uniform_buffer(lights->binding);
    float block[MLT_BLOCK_FLOATS];
    empty_block(block);
    lights->buffer = make_buffer(block);
    lights->empty = make_buffer(block);
    if (lights->buffer == 0 || lights->empty == 0) {
        set_error("glGenBuffers failed");
        mlt_lights_destroy(lights);
        return nullptr;
    }
    std::memcpy(lights->uploaded, block, sizeof(block));
    bind_point(lights, lights->buffer);
    return lights;
}

int32_t mlt_lights_publish(mlt_lights* lights, const mlt_lights_frame* frame, const mlt_light* list, int32_t count,
                           mlt_published* published) {
    clear_error();
    if (lights == nullptr) return bad("null lights");
    if (!require_gl()) return MLT_ERR_GL;
    float block[MLT_BLOCK_FLOATS];
    if (int32_t r = mlt_lights_pack(frame, list, count, lights->shadows, lights->indirect, block, published);
        r != MLT_OK) {
        return r;
    }
    mason::StateGuard guard("lights publish");
    guard.leaves_uniform_buffer(lights->binding);
    if (std::memcmp(block, lights->uploaded, sizeof(block)) != 0) {
        write(lights->buffer, 0, sizeof(block), block);
        std::memcpy(lights->uploaded, block, sizeof(block));
        lights->uploads++;
    }
    bind_point(lights, lights->buffer);
    return MLT_OK;
}

int32_t mlt_lights_set_flags(mlt_lights* lights, int32_t shadows, int32_t indirect) {
    clear_error();
    if (lights == nullptr) return bad("null lights");
    if ((shadows != 0 && shadows != 1) || (indirect != 0 && indirect != 1)) return bad("flags must be 0 or 1");
    if (!require_gl()) return MLT_ERR_GL;
    lights->shadows = shadows;
    lights->indirect = indirect;
    int32_t header[4];
    std::memcpy(header, lights->uploaded + kRowHeader * 4, sizeof(header));
    if (header[2] == shadows && header[3] == indirect) return MLT_OK;
    const mason::StateGuard guard("lights flags");
    header[2] = shadows;
    header[3] = indirect;
    std::memcpy(lights->uploaded + kRowHeader * 4, header, sizeof(header));
    write(lights->buffer, 0, sizeof(header), header);
    lights->uploads++;
    return MLT_OK;
}

int32_t mlt_lights_bind(mlt_lights* lights, int32_t none) {
    clear_error();
    if (lights == nullptr) return bad("null lights");
    if (!require_gl()) return MLT_ERR_GL;
    mason::StateGuard guard("lights bind");
    guard.leaves_uniform_buffer(lights->binding);
    bind_point(lights, none != 0 ? lights->empty : lights->buffer);
    return MLT_OK;
}

int32_t mlt_lights_attach(const mlt_lights* lights, uint32_t program, int32_t shadow_unit, int32_t indirect_unit) {
    clear_error();
    if (lights == nullptr) return bad("null lights");
    if (program == 0) return bad("no program");
    if (shadow_unit < 0 || indirect_unit < 0 || shadow_unit == indirect_unit)
        return bad("sampler units must be distinct and >= 0");
    if (!require_gl()) return MLT_ERR_GL;
    const mason::StateGuard guard("lights attach");
    const gl::Api& g = gl::api();
    gl::GLuint index = g.glGetUniformBlockIndex(program, "MasonLights");
    if (index != gl::INVALID_INDEX) g.glUniformBlockBinding(program, index, lights->binding);
    gl::GLint previous = 0;
    g.glGetIntegerv(gl::CURRENT_PROGRAM, &previous);
    g.glUseProgram(program);
    // Samplers keep their own units even while unused: two sampler types on one unit (these
    // defaulting to an albedo's unit 0) fail every draw on strict drivers.
    gl::GLint shadow = g.glGetUniformLocation(program, "u_pointShadowMap");
    if (shadow >= 0) g.glUniform1i(shadow, shadow_unit);
    gl::GLint indirect = g.glGetUniformLocation(program, "u_pointIndirectMap");
    if (indirect >= 0) g.glUniform1i(indirect, indirect_unit);
    g.glUseProgram(static_cast<gl::GLuint>(previous));
    return MLT_OK;
}

uint32_t mlt_lights_buffer(const mlt_lights* lights) { return lights == nullptr ? 0 : lights->buffer; }

int64_t mlt_lights_uploads(const mlt_lights* lights) { return lights == nullptr ? 0 : lights->uploads; }

int32_t mlt_lights_block(const mlt_lights* lights, float out[MLT_BLOCK_FLOATS]) {
    clear_error();
    if (lights == nullptr || out == nullptr) return bad("null argument");
    std::memcpy(out, lights->uploaded, sizeof(lights->uploaded));
    return MLT_OK;
}

void mlt_lights_destroy(mlt_lights* lights) {
    if (lights == nullptr) return;
    if (gl::loaded()) {
        if (lights->buffer != 0) gl::api().glDeleteBuffers(1, &lights->buffer);
        if (lights->empty != 0) gl::api().glDeleteBuffers(1, &lights->empty);
    }
    delete lights;
}

}  // extern "C"
