// GPU space for the culling kernels' inputs and draw commands, never rewritten while a queued draw may
// still read it: slices in a ring, fenced at the end of the round that wrote them.
#pragma once

#include "../render/gl_api.hpp"

#include <cstdint>
#include <vector>

namespace mason::cull {

class CommandRing {
public:
    CommandRing() = default;
    ~CommandRing() { destroy(); }
    CommandRing(const CommandRing&) = delete;
    CommandRing& operator=(const CommandRing&) = delete;

    // Reserves `bytes` in `buffer()` and returns the offset. The buffer may be a new, larger one: what was
    // reserved in the old one this round stays valid there until end_round.
    int64_t allocate(int64_t bytes);
    // After the round's last draw.
    void end_round();
    [[nodiscard]] cenda::gl::GLuint buffer() const { return buffer_; }
    [[nodiscard]] int64_t capacity() const { return capacity_; }

private:
    static constexpr int kSlices = 8;
    static constexpr int64_t kInitial = int64_t{1} << 20;
    static constexpr int64_t kMaximum = int64_t{64} << 20;

    void create(int64_t bytes);
    void grow(int64_t slice);
    bool reclaim(int slice);
    void destroy();

    int64_t alignment_ = 0;
    cenda::gl::GLsync fences_[kSlices] = {};
    bool touched_[kSlices] = {};
    std::vector<cenda::gl::GLuint> retired_;
    cenda::gl::GLuint buffer_ = 0;
    int64_t capacity_ = 0;
    int64_t slice_bytes_ = 0;
    int64_t head_ = 0;
    int current_ = -1;
};

}  // namespace mason::cull
