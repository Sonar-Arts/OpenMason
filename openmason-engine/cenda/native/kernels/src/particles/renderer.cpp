#include "renderer.hpp"

#include "../render/gl_util.hpp"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <stdexcept>

namespace mason::particles {

namespace gl = cenda::gl;

namespace {

constexpr int kSpriteUnit = 0, kDepthUnit = 1;
constexpr int32_t kLeastInstances = 1024;
constexpr int32_t kUseWindow = 600;  // frames of little use before the ring shrinks

void enable(gl::GLenum what, bool on) { on ? gl::api().glEnable(what) : gl::api().glDisable(what); }

gl::GLuint white(gl::GLenum target) {
    static constexpr unsigned char kWhite[4] = {255, 255, 255, 255};
    const gl::Api& g = gl::api();
    const cenda::render::TextureScope scope(target);
    gl::GLuint id = 0;
    g.glGenTextures(1, &id);
    g.glBindTexture(target, id);
    if (target == gl::TEXTURE_2D) g.glTexImage2D(target, 0, gl::RGBA8, 1, 1, 0, gl::RGBA, gl::UNSIGNED_BYTE, kWhite);
    else g.glTexImage3D(target, 0, gl::RGBA8, 1, 1, 1, 0, gl::RGBA, gl::UNSIGNED_BYTE, kWhite);
    g.glTexParameteri(target, gl::TEXTURE_MIN_FILTER, static_cast<gl::GLint>(gl::NEAREST));
    g.glTexParameteri(target, gl::TEXTURE_MAG_FILTER, static_cast<gl::GLint>(gl::NEAREST));
    return id;
}

}  // namespace

// What a draw changes of the host's state.
struct Renderer::Saved {
    gl::GLint program = 0, vertex_array = 0, array_buffer = 0, unit = 0, sprites = 0, sampler = 0, depth = 0, indirect = 0;
    gl::GLint blend[4] = {};
    gl::GLboolean writes = 0;
    bool blended = false, tested = false, culled = false;

    Saved() {
        const gl::Api& g = gl::api();
        g.glGetIntegerv(gl::CURRENT_PROGRAM, &program);
        g.glGetIntegerv(gl::VERTEX_ARRAY_BINDING, &vertex_array);
        g.glGetIntegerv(gl::ARRAY_BUFFER_BINDING, &array_buffer);
        g.glGetIntegerv(gl::ACTIVE_TEXTURE, &unit);
        g.glActiveTexture(gl::TEXTURE0 + kSpriteUnit);
        g.glGetIntegerv(gl::TEXTURE_BINDING_2D_ARRAY, &sprites);
        g.glGetIntegerv(gl::SAMPLER_BINDING, &sampler);
        g.glActiveTexture(gl::TEXTURE0 + kDepthUnit);
        g.glGetIntegerv(gl::TEXTURE_BINDING_2D, &depth);
        g.glActiveTexture(static_cast<gl::GLenum>(unit));
        if (gl::api43() != nullptr) g.glGetIntegerv(gl::DRAW_INDIRECT_BUFFER_BINDING, &indirect);
        g.glGetIntegerv(gl::BLEND_SRC_RGB, &blend[0]);
        g.glGetIntegerv(gl::BLEND_DST_RGB, &blend[1]);
        g.glGetIntegerv(gl::BLEND_SRC_ALPHA, &blend[2]);
        g.glGetIntegerv(gl::BLEND_DST_ALPHA, &blend[3]);
        g.glGetBooleanv(gl::DEPTH_WRITEMASK, &writes);
        blended = g.glIsEnabled(gl::BLEND) != 0;
        tested = g.glIsEnabled(gl::DEPTH_TEST) != 0;
        culled = g.glIsEnabled(gl::CULL_FACE) != 0;
    }

    void restore() const {
        const gl::Api& g = gl::api();
        g.glUseProgram(static_cast<gl::GLuint>(program));
        g.glBindVertexArray(static_cast<gl::GLuint>(vertex_array));
        g.glBindBuffer(gl::ARRAY_BUFFER, static_cast<gl::GLuint>(array_buffer));
        if (gl::api43() != nullptr) g.glBindBuffer(gl::DRAW_INDIRECT_BUFFER, static_cast<gl::GLuint>(indirect));
        g.glActiveTexture(gl::TEXTURE0 + kDepthUnit);
        g.glBindTexture(gl::TEXTURE_2D, static_cast<gl::GLuint>(depth));
        g.glActiveTexture(gl::TEXTURE0 + kSpriteUnit);
        g.glBindTexture(gl::TEXTURE_2D_ARRAY, static_cast<gl::GLuint>(sprites));
        g.glBindSampler(kSpriteUnit, static_cast<gl::GLuint>(sampler));
        g.glActiveTexture(static_cast<gl::GLenum>(unit));
        g.glBlendFuncSeparate(static_cast<gl::GLenum>(blend[0]), static_cast<gl::GLenum>(blend[1]),
                              static_cast<gl::GLenum>(blend[2]), static_cast<gl::GLenum>(blend[3]));
        g.glDepthMask(writes);
        enable(gl::BLEND, blended);
        enable(gl::DEPTH_TEST, tested);
        enable(gl::CULL_FACE, culled);
    }
};

Renderer::Renderer(const char* vertex, const char* fragment) {
    const gl::Api& g = gl::api();
    program_ = cenda::render::link_program(vertex, fragment, "particles");
    if (program_ == 0) throw std::runtime_error(cenda::render::last_error());
    const auto at = [&](const char* name) { return g.glGetUniformLocation(program_, name); };
    at_ = {at("u_viewProj"), at("u_camRight"), at("u_camUp"), at("u_camPos"), at("u_ambient"), at("u_fogDensity"),
           at("u_fogColor"), at("u_softEnabled"), at("u_depthParams")};
    gl::GLint before = 0, vertex_array = 0;
    g.glGetIntegerv(gl::CURRENT_PROGRAM, &before);
    g.glUseProgram(program_);
    g.glUniform1i(at("u_sprites"), kSpriteUnit);
    g.glUniform1i(at("u_sceneDepth"), kDepthUnit);
    g.glUseProgram(static_cast<gl::GLuint>(before));
    white_ = white(gl::TEXTURE_2D);
    white_array_ = white(gl::TEXTURE_2D_ARRAY);
    g.glGetIntegerv(gl::VERTEX_ARRAY_BINDING, &vertex_array);
    g.glGenVertexArrays(1, &vertex_array_);
    g.glBindVertexArray(vertex_array_);
    for (gl::GLuint a = 0; a < 5; a++) {
        g.glEnableVertexAttribArray(a);
        g.glVertexAttribDivisor(a, 1);
    }
    g.glBindVertexArray(static_cast<gl::GLuint>(vertex_array));
}

Renderer::~Renderer() {
    const gl::Api& g = gl::api();
    release_ring();
    g.glDeleteVertexArrays(1, &vertex_array_);
    g.glDeleteTextures(1, &white_);
    g.glDeleteTextures(1, &white_array_);
    g.glDeleteProgram(program_);
}

// ---- the ring ------------------------------------------------------------------------------------

void Renderer::release_ring() {
    for (gl::GLsync& f : fences_) {
        if (f != nullptr) gl::api().glDeleteSync(f);
        f = nullptr;
    }
    if (ring_ != 0) gl::api().glDeleteBuffers(1, &ring_);  // it lives on for draws under way
    ring_ = 0;
    segment_instances_ = 0;
}

void Renderer::allocate_ring(int32_t instances) {
    release_ring();
    const gl::Api& g = gl::api();
    gl::GLint before = 0;
    g.glGetIntegerv(gl::ARRAY_BUFFER_BINDING, &before);
    g.glGenBuffers(1, &ring_);
    g.glBindBuffer(gl::ARRAY_BUFFER, ring_);
    g.glBufferData(gl::ARRAY_BUFFER, static_cast<gl::GLsizeiptr>(instances) * MFX_RECORD_SIZE * static_cast<gl::GLsizeiptr>(kSegments),
                   nullptr, gl::STREAM_DRAW);
    g.glBindBuffer(gl::ARRAY_BUFFER, static_cast<gl::GLuint>(before));
    segment_instances_ = instances;
    segment_ = kSegments - 1;
    stats_.reallocations++;
}

// Shrinks the ring after a window of frames that never used a quarter of it.
void Renderer::follow_use(int32_t count) {
    peak_ = std::max(peak_, count);
    if (++peak_frames_ < kUseWindow) return;
    const int32_t want = std::max(kLeastInstances, static_cast<int32_t>(std::bit_ceil(static_cast<uint32_t>(peak_) * 2)));
    if (static_cast<int64_t>(peak_) * 4 < segment_instances_ && want < segment_instances_) allocate_ring(want);
    peak_ = peak_frames_ = 0;
}

void Renderer::await(size_t segment) {
    gl::GLsync& f = fences_[segment];
    if (f == nullptr) return;
    gl::GLenum status = gl::api().glClientWaitSync(f, 0, 0);
    if (status == gl::TIMEOUT_EXPIRED) {
        stats_.fence_waits++;
        while (status == gl::TIMEOUT_EXPIRED) status = gl::api().glClientWaitSync(f, gl::SYNC_FLUSH_COMMANDS_BIT, 1'000'000'000);
    }
    gl::api().glDeleteSync(f);
    f = nullptr;
}

// A later fence covers what an earlier one did.
void Renderer::fence() {
    if (fences_[segment_] != nullptr) gl::api().glDeleteSync(fences_[segment_]);
    fences_[segment_] = gl::api().glFenceSync(gl::SYNC_GPU_COMMANDS_COMPLETE, 0);
}

void Renderer::upload() {
    const int32_t n = batch_.count();
    if (n > segment_instances_) {
        allocate_ring(std::max(kLeastInstances, static_cast<int32_t>(std::bit_ceil(static_cast<uint32_t>(n)))));
    }
    segment_ = (segment_ + 1) % kSegments;
    await(segment_);
    const gl::Api& g = gl::api();
    const auto size = static_cast<gl::GLsizeiptr>(n) * MFX_RECORD_SIZE;
    const auto offset = static_cast<gl::GLsizeiptr>(segment_) * segment_instances_ * MFX_RECORD_SIZE;
    gl::GLint before = 0;
    g.glGetIntegerv(gl::ARRAY_BUFFER_BINDING, &before);
    g.glBindBuffer(gl::ARRAY_BUFFER, ring_);
    void* to = g.glMapBufferRange(gl::ARRAY_BUFFER, offset, size,
                                  gl::MAP_WRITE_BIT | gl::MAP_INVALIDATE_RANGE_BIT | gl::MAP_UNSYNCHRONIZED_BIT);
    if (to != nullptr) {
        batch_.pack(to);
        uploaded_ = g.glUnmapBuffer(gl::ARRAY_BUFFER) != 0;  // 0: the contents were lost, so the frame goes without
    } else {
        fallback_.resize(static_cast<size_t>(size));
        batch_.pack(fallback_.data());
        g.glBufferSubData(gl::ARRAY_BUFFER, offset, size, fallback_.data());
        uploaded_ = true;
    }
    g.glBindBuffer(gl::ARRAY_BUFFER, static_cast<gl::GLuint>(before));
    if (uploaded_) stats_.uploaded_bytes += size;
}

// ---- the frame -----------------------------------------------------------------------------------

int32_t Renderer::prepare(System& system, const mfx_frame& frame) {
    frame_ = frame;
    prepared_ = true;
    uploaded_ = false;
    stats_.drawn = stats_.draw_calls = 0;
    if (system.gpu() != nullptr && gl::api43() == nullptr) system.fall_back_to_cpu();
    gpu_active_ = system.gpu() != nullptr;
    const int32_t n = batch_.prepare(system, frame);
    follow_use(n);
    if (n > 0) upload();
    if (gpu_active_) {
        const StateGuard guard("particle kernels", kResetsBuffers | kResetsIndexed);
        if (!gpu_ || gpu_->system() != &system) {
            gpu_.reset();
            gpu_ = std::make_unique<GpuBackend>(system);
        }
        const int64_t offset = static_cast<int64_t>(segment_) * segment_instances_ * MFX_RECORD_SIZE;
        gpu_->step(frame, ring_, offset, uploaded_ ? n : 0, batch_.sorted());
        if (gpu_->merged() && uploaded_) fence();  // it copies the records
    }
    return n;
}

bool Renderer::begin(int32_t part, gl::GLuint depth) {
    draws_.clear();
    if (!prepared_ || (part == MFX_DRAW_FRONT && frame_.splits == 0)) return false;
    if (depth != 0) frame_.depth = depth;
    if (frame_.splits == 0) part = MFX_DRAW_ALL;
    const bool behind = part != MFX_DRAW_FRONT, front = part != MFX_DRAW_BEHIND;
    if (uploaded_ && !(gpu_active_ && gpu_->merged())) {
        const int32_t first = behind ? 0 : batch_.behind();
        const int32_t last = front ? batch_.count() : batch_.behind();
        if (last > first) {
            const int64_t start = static_cast<int64_t>(segment_) * segment_instances_ + first;
            draws_.push_back({ring_, start * MFX_RECORD_SIZE, last - first, 0, 0});
        }
    }
    if (gpu_active_) {
        if (behind) gpu_->draws(true, draws_);
        if (front) gpu_->draws(false, draws_);
    }
    if (draws_.empty()) return false;

    if (restores_) {
        if (!saved_) saved_ = std::make_unique<Saved>(); else *saved_ = Saved();
        // The host's uniforms may bind textures and blocks of its own.
        guard_.begin("particles", 0, kLeavesTextures | kLeavesIndexed).checks_unit(kSpriteUnit).checks_unit(kDepthUnit);
    }
    const gl::Api& g = gl::api();
    const float* v = frame_.view;
    g.glUseProgram(program_);
    g.glUniformMatrix4fv(at_.view_projection, 1, gl::FALSE_, view_projection(frame_).data());
    g.glUniform3f(at_.right, v[0], v[4], v[8]);
    g.glUniform3f(at_.up, v[1], v[5], v[9]);
    g.glUniform3f(at_.camera, frame_.camera[0], frame_.camera[1], frame_.camera[2]);
    g.glUniform1f(at_.ambient, frame_.ambient);
    g.glUniform1f(at_.fog_density, frame_.fog_density);
    g.glUniform3f(at_.fog_color, frame_.fog_color[0], frame_.fog_color[1], frame_.fog_color[2]);
    g.glUniform1i(at_.soft, frame_.depth != 0 ? 1 : 0);
    g.glUniform2f(at_.depth, frame_.projection[10], frame_.projection[14]);
    return true;
}

int32_t Renderer::end() {
    if (draws_.empty()) return 0;
    const gl::Api& g = gl::api();
    g.glUseProgram(program_);
    g.glActiveTexture(gl::TEXTURE0 + kDepthUnit);
    g.glBindTexture(gl::TEXTURE_2D, frame_.depth != 0 ? frame_.depth : white_);
    g.glActiveTexture(gl::TEXTURE0 + kSpriteUnit);
    g.glBindTexture(gl::TEXTURE_2D_ARRAY, frame_.sprites != 0 ? frame_.sprites : white_array_);
    g.glBindSampler(kSpriteUnit, 0);  // one a UI library left there would filter in its way
    g.glEnable(gl::BLEND);
    g.glBlendFuncSeparate(gl::ONE, gl::ONE_MINUS_SRC_ALPHA, gl::ONE, gl::ONE_MINUS_SRC_ALPHA);
    g.glEnable(gl::DEPTH_TEST);
    g.glDepthMask(0);
    g.glDisable(gl::CULL_FACE);
    g.glBindVertexArray(vertex_array_);
    int32_t n = 0;
    for (const Draw& d : draws_) {
        draw(d);
        n += d.count;
    }
    stats_.draw_calls += static_cast<int32_t>(draws_.size());
    stats_.drawn += n;
    draws_.clear();
    if (restores_) {
        saved_->restore();
        guard_.end();
    }
    return n;
}

void Renderer::draw(const Draw& d) {
    const gl::Api& g = gl::api();
    g.glBindBuffer(gl::ARRAY_BUFFER, d.records);
    const auto at = [&](int64_t offset) { return reinterpret_cast<const void*>(static_cast<std::uintptr_t>(d.offset + offset)); };
    constexpr gl::GLsizei stride = MFX_RECORD_SIZE;
    g.glVertexAttribPointer(0, 3, gl::FLOAT, 0, stride, at(0));
    g.glVertexAttribPointer(1, 4, gl::UNSIGNED_BYTE, 1, stride, at(12));
    g.glVertexAttribPointer(2, 2, gl::HALF_FLOAT, 0, stride, at(16));
    g.glVertexAttribIPointer(3, 2, gl::UNSIGNED_SHORT, stride, at(20));
    g.glVertexAttribPointer(4, 4, gl::HALF_FLOAT, 0, stride, at(24));
    if (d.indirect != 0) {
        g.glBindBuffer(gl::DRAW_INDIRECT_BUFFER, d.indirect);
        gl::api43()->glDrawArraysIndirect(gl::TRIANGLE_STRIP, reinterpret_cast<const void*>(static_cast<std::uintptr_t>(d.indirect_offset)));
        g.glBindBuffer(gl::DRAW_INDIRECT_BUFFER, 0);
    } else {
        g.glDrawArraysInstanced(gl::TRIANGLE_STRIP, 0, 4, d.count);
        fence();
    }
}

mfx_renderer_info Renderer::info() const {
    mfx_renderer_info out = stats_;
    out.ring_bytes = static_cast<int64_t>(segment_instances_) * MFX_RECORD_SIZE * static_cast<int64_t>(kSegments);
    out.segment_instances = segment_instances_;
    if (gpu_) {
        out.gpu = 1;
        out.gpu_bytes = gpu_->bytes();
        out.gpu_alive = gpu_->alive();
        out.gpu_visible = gpu_->visible();
        out.gpu_pools = gpu_->pool_count();
        out.gpu_spawns_dropped = gpu_->spawns_dropped();
    }
    return out;
}

}  // namespace mason::particles
