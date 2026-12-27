// Private to the model editing core (mason/model_edit.h).
#pragma once

#include "../model/mesh_math.hpp"
#include "mason/model_edit.h"

#include <chrono>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace mason::edit {

using cenda::model::V3;

// A call that cannot be done. The C functions turn it into its code and med_last_error.
struct Refused : std::runtime_error {
    int32_t code;
    Refused(int32_t code_, const std::string& why) : std::runtime_error(why), code(code_) {}
};

inline constexpr float kMatchEpsilon = 1e-3f;  // two vertices a user means to be one
inline constexpr float kDegenerateSq = cenda::model::kDegenerateNormalEpsilon * cenda::model::kDegenerateNormalEpsilon;

inline V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline V3 operator*(V3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }

inline V3 at(const float* xyz, int64_t i) { return {xyz[i * 3], xyz[i * 3 + 1], xyz[i * 3 + 2]}; }
inline void put(float* xyz, int64_t i, V3 p) {
    xyz[i * 3] = p.x;
    xyz[i * 3 + 1] = p.y;
    xyz[i * 3 + 2] = p.z;
}

inline int32_t size32(size_t n) { return static_cast<int32_t>(n); }

template <typename T>
std::span<const T> view(const co_mesh* mesh, int32_t which) {
    const void* data = nullptr;
    const int64_t n = mesh != nullptr ? co_mesh_array(mesh, which, &data) : -1;
    return n > 0 ? std::span<const T>(static_cast<const T*>(data), static_cast<size_t>(n)) : std::span<const T>();
}

// One of med_change's times.
class Timed {
public:
    explicit Timed(int64_t& total) : total_(total), start_(std::chrono::steady_clock::now()) {}
    ~Timed() {
        const auto spent = std::chrono::steady_clock::now() - start_;
        total_ += std::max<int64_t>(1, std::chrono::duration_cast<std::chrono::nanoseconds>(spent).count());
    }
    Timed(const Timed&) = delete;
    Timed& operator=(const Timed&) = delete;

private:
    int64_t& total_;
    std::chrono::steady_clock::time_point start_;
};

}  // namespace mason::edit
