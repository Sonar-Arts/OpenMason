// "Which points are near this one", for one distance: a hash grid with cells of that size.
#pragma once

#include "common.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace mason::edit {

class PointGrid {
public:
    PointGrid(std::span<const float> xyz, float distance) : xyz_(xyz), cell_(distance) {
        next_.assign(xyz.size() / 3, -1);
        cells_.reserve(next_.size());
        for (size_t i = 0; i < next_.size(); ++i) {
            const V3 p = at(xyz.data(), static_cast<int64_t>(i));
            auto [cell, made] = cells_.try_emplace(key(coord(p.x), coord(p.y), coord(p.z)), size32(i));
            if (!made) next_[i] = std::exchange(cell->second, size32(i));
        }
    }

    // f(point, distance squared) for every point within the distance, and maybe some a little further.
    template <typename F>
    void each_near(V3 p, F&& f) const {
        const int64_t x = coord(p.x), y = coord(p.y), z = coord(p.z);
        for (int64_t dx = -1; dx <= 1; ++dx) {
            for (int64_t dy = -1; dy <= 1; ++dy) {
                for (int64_t dz = -1; dz <= 1; ++dz) {
                    const auto cell = cells_.find(key(x + dx, y + dy, z + dz));
                    if (cell == cells_.end()) continue;
                    for (int32_t i = cell->second; i >= 0; i = next_[static_cast<size_t>(i)]) {
                        const V3 d = at(xyz_.data(), i) - p;
                        f(i, d.x * d.x + d.y * d.y + d.z * d.z);
                    }
                }
            }
        }
    }

private:
    int64_t coord(float v) const {
        const double c = std::floor(static_cast<double>(v / cell_));
        return std::fabs(c) < 9.0e18 ? static_cast<int64_t>(c) : 0;
    }
    // Cells that share a key only cost comparisons.
    static uint64_t key(int64_t x, int64_t y, int64_t z) {
        return static_cast<uint64_t>(x) * 0x9E3779B97F4A7C15u ^ static_cast<uint64_t>(y) * 0xC2B2AE3D27D4EB4Fu ^
               static_cast<uint64_t>(z) * 0x165667B19E3779F9u;
    }

    std::span<const float> xyz_;
    float cell_;
    std::unordered_map<uint64_t, int32_t> cells_;  // the last point of each
    std::vector<int32_t> next_;
};

}  // namespace mason::edit
