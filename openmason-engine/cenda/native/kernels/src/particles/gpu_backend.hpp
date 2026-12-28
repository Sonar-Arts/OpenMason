// The GPU's side of a particle system: its GPU effects simulated in compute kernels (GL 4.3) and written as the records
// the CPU's particles are drawn from.
//
// PER EFFECT A POOL of fixed capacity: particle state, a stack of free slots, two lists of the living, counters, indirect
// commands, an inbox for sub-emitter children, its records and a ring for events. What a sub-emitter spawns has a pool
// with its parent's; parents go first, so children are born in the same frame, all on the GPU. Nothing is waited for:
// sizes are indirect, and counters, events and live counts per owner come back through rings of fenced buffers.
//
// ONE SORT FOR EVERYTHING. When something alpha-blended is in play, the CPU's records and every pool's go into one buffer
// with back-to-front keys, one bitonic sort orders them, and two indirect draws replace all others.
#pragma once

#include "../compute/kernel.hpp"
#include "batch.hpp"
#include "particle_system.hpp"

#include "mason/particle_gpu.h"

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace mason::particles {

// A buffer of the GPU's, counted in `total` while it lives.
class GpuBuffer {
public:
    GpuBuffer() = default;
    GpuBuffer(int64_t bytes, int64_t& total);
    ~GpuBuffer() { release(); }
    GpuBuffer(GpuBuffer&& o) noexcept { *this = std::move(o); }
    GpuBuffer& operator=(GpuBuffer&& o) noexcept;
    GpuBuffer(const GpuBuffer&) = delete;
    GpuBuffer& operator=(const GpuBuffer&) = delete;

    void upload(const void* data, int64_t bytes) const;
    void clear() const;
    [[nodiscard]] cenda::gl::GLuint id() const { return id_; }
    [[nodiscard]] int64_t bytes() const { return bytes_; }

private:
    void release();
    cenda::gl::GLuint id_ = 0;
    int64_t bytes_ = 0;
    int64_t* total_ = nullptr;
};

// Copies of what the GPU wrote, read once it is done with them, never waited for.
class Readback {
public:
    static constexpr int kSlots = 3;
    Readback() = default;
    ~Readback() { release(); }
    Readback(const Readback&) = delete;
    Readback& operator=(const Readback&) = delete;

    // Drops what is on its way.
    void resize(int64_t bytes, int64_t& total);
    // Copies buffers one after another into the next slot; -1 when the GPU is that many frames behind.
    int queue(std::initializer_list<const GpuBuffer*> sources, std::initializer_list<int64_t> sizes);
    void harvest(const std::function<void(int slot, const std::byte* data)>& take);

private:
    void release();
    std::array<cenda::gl::GLuint, kSlots> buffers_{};
    std::array<const std::byte*, kSlots> mapped_{};  // null without persistent mapping
    std::array<cenda::gl::GLsync, kSlots> fences_{};
    int64_t bytes_ = 0;
    int64_t* total_ = nullptr;
    int next_ = 0;
};

// What one glDraw takes: records in a buffer, or an indirect command for them.
struct Draw {
    cenda::gl::GLuint records;
    int64_t offset;
    int32_t count;  // with an indirect command as last read back, for the statistics
    cenda::gl::GLuint indirect;
    int64_t indirect_offset;
};

class GpuBackend {
public:
    explicit GpuBackend(System& system);
    ~GpuBackend();
    GpuBackend(const GpuBackend&) = delete;
    GpuBackend& operator=(const GpuBackend&) = delete;

    [[nodiscard]] const System* system() const { return &system_; }

    void set_volume(const int32_t origin[3], const int32_t size[3], const uint8_t* heights);
    void set_ground(double x, double z, float cell, int32_t width, int32_t depth, const float* heights);

    // Reads back, steps every pool and, in a merged frame, sorts. `records` holds the CPU's `count` from `offset`.
    void step(const mfx_frame& frame, cenda::gl::GLuint records, int64_t offset, int32_t count, bool sorted);
    // Whether the CPU's records are in the last step's sort.
    [[nodiscard]] bool merged() const { return merged_; }
    void draws(bool behind, std::vector<Draw>& out);

    [[nodiscard]] int64_t bytes() const { return bytes_; }
    [[nodiscard]] int32_t alive() const;
    [[nodiscard]] int32_t visible() const;
    [[nodiscard]] int64_t spawns_dropped() const;
    [[nodiscard]] int32_t pool_count() const { return static_cast<int32_t>(pools_.size()); }
    [[nodiscard]] int32_t event_capacity(int32_t effect) const;

private:
    struct Pool;
    enum Merged { kBegin, kCpuKeys, kPad, kLocal, kGlobal, kGather, kDraw, kMergedKernels };

    [[nodiscard]] Pool* pool(int32_t effect) const;
    void create_pool(const Compiled& effect, Pool* adopt);
    void swap_replaced();
    void reorder();
    void grow_owners(int32_t slots);
    void grow_merged(int64_t records);
    void begin_merged(const mfx_frame& frame, cenda::gl::GLuint records, int64_t offset, int32_t count);
    void finish_merged();
    void sort_blocks(uint32_t stage);
    void run(Pool& pool, const mfx_frame& frame, float dt, const float shift[3], int32_t requests);
    int32_t upload_requests(Pool& pool);
    void bind_inboxes(const compute::Kernel& kernel, const Pool& pool) const;

    System& system_;
    int64_t bytes_ = 0;
    std::vector<std::unique_ptr<Pool>> pools_;  // what spawns before what it spawns into
    bool order_stale_ = false;
    std::vector<int32_t> requests_by_effect_;
    std::array<float, 24> planes_{};
    Point anchor_;
    bool anchored_ = false;
    bool barrier_due_ = false;
    int64_t frame_ = 0;
    bool merged_ = false;

    GpuBuffer dummy_, volume_, ground_, owner_live_;
    int32_t owner_slots_ = 256;
    int32_t volume_origin_[3] = {}, volume_size_[3] = {};
    bool has_volume_ = false;
    double ground_x_ = 0, ground_z_ = 0;
    float ground_cell_ = 1.F;
    int32_t ground_size_[2] = {};
    bool has_ground_ = false;

    std::array<compute::Kernel, kMergedKernels> kernels_;
    GpuBuffer blend_, keys_, values_, sorted_records_, merged_counters_, merged_args_;
    int32_t merged_capacity_ = 0;
    int32_t sort_size_ = MPG_SORT_BLOCK;
    int32_t last_merged_ = 0, last_behind_ = 0, last_cpu_ = 0;

    Readback readback_;
    struct Taken {
        int64_t frame;
        int32_t cpu;
        bool merged;
    };
    std::array<Taken, Readback::kSlots> taken_{};
    std::vector<unsigned char> staging_;
};

}  // namespace mason::particles
