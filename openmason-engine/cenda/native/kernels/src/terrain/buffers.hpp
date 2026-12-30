// The GPU memory behind terrain meshes: the upload ring, the shared quad indices and the growing buffers
// meshes are sub-allocated from.
#pragma once

#include "../render/gl_api.hpp"
#include "arena.hpp"
#include "mason/vram.h"

#include <cstdint>
#include <memory>
#include <vector>

namespace mason::terrain {

namespace gl = cenda::gl;

// The last failure's text, for mtr_last_error.
void set_error(const char* text);
const char* last_error();

// Quads one draw can address through the shared 16-bit indices.
inline constexpr int32_t kQuadsPerDraw = 65536 / 4;

// Persistently mapped upload memory in fenced slices: one memcpy, then a copy on the GPU's timeline.
class StagingRing {
public:
    ~StagingRing();
    // False when the ring cannot take it (not supported, too large, unaligned): upload directly.
    bool upload(gl::GLuint target, int64_t offset, const void* data, int64_t bytes);
    [[nodiscard]] int64_t bytes() const { return capacity_; }

private:
    static constexpr int kSlices = 4;

    bool create();
    void fence(int slice);
    void wait(int slice);

    bool tried_ = false;
    gl::GLuint buffer_ = 0;
    int64_t capacity_ = 0;
    int64_t slice_bytes_ = 0;
    unsigned char* mapped_ = nullptr;
    gl::GLsync fences_[kSlices] = {};
    int64_t head_ = 0;
    int current_ = -1;
};

// What every arena of a context shares.
struct Context {
    bool dry = false;     // bookkeeping only: no GL at all
    bool sparse = true;   // may use sparse buffers
    bool staging = true;  // may use the ring
    int32_t quad_unit = 7;
    int64_t dry_page = 65536;

    StagingRing ring;
    int64_t mesh_bytes = 0;  // GPU memory of the arenas, resident pages only

    ~Context();
    // The element buffer of quads without indices of their own: pulled quads (0 2 1, 0 3 2) or stored ones
    // (0 1 2, 0 2 3).
    gl::GLuint quad_indices(bool stored);
    // Sparse buffers can be used here; asks GL once.
    bool sparse_ready();
    [[nodiscard]] int64_t page_bytes() const { return page_; }
    void upload(gl::GLuint buffer, int64_t offset, const void* data, int64_t bytes);

private:
    gl::GLuint quads_[2] = {0, 0};
    int sparse_state_ = -1;
    int64_t page_ = 0;
};

// One GL buffer of fixed-size elements that grows and shrinks by its policy. Two ways to grow:
//  - copy: a new, larger buffer and the live segments packed into it on the GPU;
//  - sparse: address space reserved up front and pages committed under what is uploaded, so nothing is
//    copied; pages nothing lies on any more are given back once the GPU is past the draws that read them.
class BufferArena {
public:
    // `reserve_bytes`: address space a sparse arena sets aside at least; inside it growing copies nothing.
    BufferArena(Context& context, int32_t element_bytes, int64_t initial_bytes, const mvr_arena& policy, int32_t align,
                int64_t reserve_bytes = 0);
    ~BufferArena();
    BufferArena(const BufferArena&) = delete;
    BufferArena& operator=(const BufferArena&) = delete;

    // Null when it cannot fit (last_error says why). `limit` (elements, 0 = none) stops growth.
    Segment* add(const void* data, int32_t count, int64_t limit = 0);
    void remove(Segment* segment);
    // Gives memory back. True when it did.
    bool trim();

    [[nodiscard]] gl::GLuint buffer() const { return buffer_; }
    // Changes with buffer().
    [[nodiscard]] int32_t generation() const { return generation_; }
    [[nodiscard]] bool sparse() const { return page_ > 0; }
    [[nodiscard]] int64_t bytes() const { return bytes_; }
    [[nodiscard]] const ArenaAllocator& layout() const { return allocator_; }

private:
    Segment* allocate(int32_t count, int64_t limit);
    void resize(int64_t capacity);
    void commit(int64_t from, int64_t to);
    bool sweep();
    [[nodiscard]] std::vector<bool> dead_pages() const;
    void decommit(const std::vector<bool>& dead);
    [[nodiscard]] gl::GLuint reserve(int64_t bytes) const;
    void track(int64_t delta);

    Context& context_;
    int32_t element_;
    mvr_arena policy_;
    int64_t initial_;
    ArenaAllocator allocator_;
    gl::GLuint buffer_ = 0;
    int32_t generation_ = 0;
    int64_t bytes_ = 0;

    // Sparse mode.
    int64_t page_ = 0;
    int64_t reserved_ = 0;
    std::vector<bool> pages_;
    int64_t committed_ = 0;  // pages
    gl::GLsync pending_fence_ = nullptr;
    std::vector<bool> pending_;
    int32_t swept_revision_ = -1;
};

}  // namespace mason::terrain
