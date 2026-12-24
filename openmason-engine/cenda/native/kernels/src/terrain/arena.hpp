// Where the meshes of one GPU buffer lie: a free list over element units. Pure bookkeeping, no GL.
#pragma once

#include <cstdint>
#include <vector>

namespace mason::terrain {

// A range of the arena. The allocator moves it when it compacts, so read `offset` when drawing.
struct Segment {
    int32_t offset;
    int32_t length;
    bool free;
    Segment* prev = nullptr;
    Segment* next = nullptr;
};

// One copy a compaction needs, from the old buffer into the new one.
struct Move {
    int32_t from;
    int32_t to;
    int32_t length;
};

class ArenaAllocator {
public:
    explicit ArenaAllocator(int32_t capacity);
    ~ArenaAllocator();
    ArenaAllocator(const ArenaAllocator&) = delete;
    ArenaAllocator& operator=(const ArenaAllocator&) = delete;

    // Best fit, carved off the END of the free span. Null when no span is long enough.
    Segment* allocate(int32_t length);
    // The segment is gone after this (it may be merged into a neighbour).
    void release(Segment* segment);
    // More free space at the tail; nothing moves. `capacity` >= the current one.
    void extend(int64_t capacity);
    // Packs the live segments at the TAIL of a new capacity (>= used). A segment that keeps its offset still
    // has its Move: the copy goes into a fresh buffer.
    std::vector<Move> compact(int64_t capacity);

    [[nodiscard]] int64_t capacity() const { return capacity_; }
    [[nodiscard]] int64_t used() const { return used_; }
    // Changes whenever a live segment comes, goes or moves.
    [[nodiscard]] int32_t revision() const { return revision_; }
    [[nodiscard]] const Segment* first() const { return head_; }

private:
    static void absorb_next(Segment* a);

    Segment* head_;
    int64_t capacity_;
    int64_t used_ = 0;
    int32_t revision_ = 0;
};

}  // namespace mason::terrain
