// Between the simulation and the GPU: which particles show, back to front, as the records the shaders read. No GL.
#pragma once

#include "mason/particles.h"

#include <array>
#include <cstdint>
#include <vector>

namespace mason::particles {

class System;
class SpriteLayout;

// projection * view, column-major.
std::array<float, 16> view_projection(const mfx_frame& frame);
// The six sides of what a view-projection shows, unit normals inward: a b c d each.
std::array<float, 24> frustum_planes(const std::array<float, 16>& view_projection);
// Whether the camera is on the side of the split plane its normal points to.
bool camera_above(const mfx_frame& frame);

class Batch {
public:
    int32_t prepare(const System& system, const mfx_frame& frame);
    // count() records of MFX_RECORD_SIZE bytes. The system must be as prepare() saw it.
    void pack(void* records) const;

    [[nodiscard]] int32_t count() const { return static_cast<int32_t>(count_); }
    [[nodiscard]] int32_t behind() const { return static_cast<int32_t>(behind_); }  // the first ones: beyond the split plane
    [[nodiscard]] bool sorted() const { return sorted_; }
    [[nodiscard]] const int32_t* order() const { return visible_.data(); }
    [[nodiscard]] int64_t scratch_bytes() const;

private:
    void sort(float nearest, float farthest);
    void split(const mfx_frame& frame);

    const System* system_ = nullptr;
    std::vector<int32_t> visible_, visible_scratch_;
    std::vector<uint16_t> keys_, keys_scratch_;
    std::vector<float> size_, depth_;  // by particle
    float offset_[3] = {};             // from the anchor to render space
    size_t count_ = 0, behind_ = 0;
    bool sorted_ = false;
};

}  // namespace mason::particles
