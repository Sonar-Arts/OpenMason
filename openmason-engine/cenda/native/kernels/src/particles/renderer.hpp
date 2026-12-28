// Draws a particle system: one upload a frame, one instanced draw for every mix of effects, blending, orientation and
// sprites, or two around a surface such as water (mason/particles.h).
#pragma once

#include "../render/gl_guard.hpp"
#include "batch.hpp"
#include "gpu_backend.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

namespace mason::particles {

class Renderer {
public:
    Renderer(const char* vertex, const char* fragment);  // throws std::runtime_error with the driver's log
    ~Renderer();
    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;

    int32_t prepare(System& system, const mfx_frame& frame);
    bool begin(int32_t part, cenda::gl::GLuint depth);
    int32_t end();

    void set_restores(bool restores) { restores_ = restores; }
    [[nodiscard]] cenda::gl::GLuint program() const { return program_; }
    [[nodiscard]] const Batch& batch() const { return batch_; }
    [[nodiscard]] GpuBackend* gpu() const { return gpu_.get(); }
    [[nodiscard]] mfx_renderer_info info() const;

private:
    struct Saved;
    static constexpr size_t kSegments = 3;

    void upload();
    void allocate_ring(int32_t instances);
    void release_ring();
    void follow_use(int32_t count);
    void await(size_t segment);
    void fence();
    void draw(const Draw& d);

    cenda::gl::GLuint program_ = 0, vertex_array_ = 0, white_ = 0, white_array_ = 0;
    struct {
        cenda::gl::GLint view_projection, right, up, camera, ambient, fog_density, fog_color, soft, depth;
    } at_{};
    Batch batch_;
    std::unique_ptr<GpuBackend> gpu_;
    bool gpu_active_ = false;  // the prepared system is the GPU backend's

    // A ring as large as what shows, not as the budget.
    cenda::gl::GLuint ring_ = 0;
    std::array<cenda::gl::GLsync, kSegments> fences_{};
    size_t segment_ = kSegments - 1;
    int32_t segment_instances_ = 0;
    int32_t peak_ = 0, peak_frames_ = 0;
    std::vector<unsigned char> fallback_;

    mfx_frame frame_{};
    bool prepared_ = false, uploaded_ = false;
    std::vector<Draw> draws_;
    std::unique_ptr<Saved> saved_;
    SplitGuard guard_;
    bool restores_ = true;
    mfx_renderer_info stats_{};
};

}  // namespace mason::particles
