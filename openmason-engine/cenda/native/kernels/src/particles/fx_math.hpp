// The numbers of the particle runtime. Its results are those of the Java simulation it replaced, bit for bit
// (ctest editor_fx replays recordings of it), so casts, rounding, min / max and random numbers follow Java's rules.
#pragma once

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>

namespace mason::particles {

// For what only runs on several particles at once when it is part of their loop.
#if defined(_MSC_VER)
#define MASON_INLINE __forceinline
#else
#define MASON_INLINE inline __attribute__((always_inline))
#endif

inline constexpr double kPi = 3.141592653589793;
inline constexpr float kTwoPi = static_cast<float>(2 * kPi);

// (int) v: towards zero, saturating, NaN = 0.
inline int32_t to_int(double v) {
    if (v > -2147483649.0 && v < 2147483648.0) return static_cast<int32_t>(v);
    return v > 0 ? std::numeric_limits<int32_t>::max() : v < 0 ? std::numeric_limits<int32_t>::min() : 0;
}
// (int) Math.floor(v), written so that a loop of it runs on several values at once.
MASON_INLINE int32_t floor_int(double v) {
    v = v > -2147483648.0 ? v : v == v ? -2147483648.0 : 0.0;
    v = v < 2147483647.0 ? v : 2147483647.0;
    const auto i = static_cast<int32_t>(v);
    return i - static_cast<int32_t>(static_cast<double>(i) > v);
}
// Math.round: half up.
inline int32_t round_int(float v) { return floor_int(static_cast<double>(v) + 0.5); }
// Math.min / Math.max: NaN wins, -0 is below 0.
inline float min_of(float a, float b) {
    if (std::isnan(a) || a < b) return a;
    return std::isnan(b) || b < a || std::signbit(b) ? b : a;
}
inline float max_of(float a, float b) {
    if (std::isnan(a) || a > b) return a;
    return std::isnan(b) || b > a || std::signbit(a) ? b : a;
}
inline float cosine(float v) { return static_cast<float>(std::cos(static_cast<double>(v))); }
inline float sine(float v) { return static_cast<float>(std::sin(static_cast<double>(v))); }
inline float exponential(float v) { return static_cast<float>(std::exp(static_cast<double>(v))); }
inline float radians(float degrees) { return static_cast<float>(static_cast<double>(degrees) * (kPi / 180.0)); }

// xorshift, its seed scrambled by SplitMix64.
class Random {
public:
    explicit Random(uint64_t seed) { set_seed(seed); }
    void set_seed(uint64_t seed) {
        uint64_t z = seed + 0x9E3779B97F4A7C15ULL;
        z = (z ^ (z >> 30U)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27U)) * 0x94D049BB133111EBULL;
        z ^= z >> 31U;
        state_ = z == 0 ? 0x2545F4914F6CDD1DULL : z;
    }
    uint64_t next() {
        state_ ^= state_ << 13U;
        state_ ^= state_ >> 7U;
        state_ ^= state_ << 17U;
        return state_;
    }
    // In [0, 1).
    float unit() { return static_cast<float>(next() >> 40U) * 0x1.0p-24F; }
    float range(float min, float span) { return span == 0.F ? min : min + unit() * span; }
    int32_t below(int32_t bound) {
        return static_cast<int32_t>(static_cast<int64_t>(next() >> 33U) * bound >> 31U);
    }

private:
    uint64_t state_ = 0;
};

// ---- value noise with quintic interpolation and its analytic gradient -----------------------------

MASON_INLINE float lattice(int32_t x, int32_t y, int32_t z) {
    uint32_t h = static_cast<uint32_t>(x) * 0x27D4EB2DU ^ static_cast<uint32_t>(y) * 0x165667B1U
                 ^ static_cast<uint32_t>(z) * 0x5BD1E995U;
    h ^= h >> 15U;
    h *= 0x2C1B3C6DU;
    h ^= h >> 12U;
    h *= 0x297A2D39U;
    h ^= h >> 15U;
    return static_cast<float>(h & 0xFFFFFFU) * (2.F / 0xFFFFFF) - 1.F;
}

struct NoiseSample {
    float value;  // in about [-1, 1]
    float dx, dy, dz;
};

// Without a branch, so that a loop of it runs on several particles at once.
MASON_INLINE NoiseSample noise_at(float x, float y, float z) {
    const int32_t ix = floor_int(static_cast<double>(x)), iy = floor_int(static_cast<double>(y)), iz = floor_int(static_cast<double>(z));
    // Past 2^31 a float has no fraction left.
    const auto whole = [](float v, int32_t i) { return std::fabs(v) < 2147483648.F ? static_cast<float>(i) : v; };
    const auto next = [](int32_t v) { return static_cast<int32_t>(static_cast<uint32_t>(v) + 1U); };
    const int32_t jx = next(ix), jy = next(iy), jz = next(iz);
    const float wx = x - whole(x, ix), wy = y - whole(y, iy), wz = z - whole(z, iz);
    const float ux = wx * wx * wx * (wx * (wx * 6.F - 15.F) + 10.F);
    const float uy = wy * wy * wy * (wy * (wy * 6.F - 15.F) + 10.F);
    const float uz = wz * wz * wz * (wz * (wz * 6.F - 15.F) + 10.F);
    const float a = lattice(ix, iy, iz), b = lattice(jx, iy, iz), c = lattice(ix, jy, iz), d = lattice(jx, jy, iz);
    const float e = lattice(ix, iy, jz), f = lattice(jx, iy, jz), g = lattice(ix, jy, jz), h = lattice(jx, jy, jz);
    const float k1 = b - a, k2 = c - a, k3 = e - a;
    const float k4 = a - b - c + d, k5 = a - c - e + g, k6 = a - b - e + f;
    const float k7 = -a + b + c - d + e - f - g + h;
    const float dux = 30.F * wx * wx * (wx * (wx - 2.F) + 1.F);
    const float duy = 30.F * wy * wy * (wy * (wy - 2.F) + 1.F);
    const float duz = 30.F * wz * wz * (wz * (wz - 2.F) + 1.F);
    return {a + k1 * ux + k2 * uy + k3 * uz + k4 * ux * uy + k5 * uy * uz + k6 * uz * ux + k7 * ux * uy * uz,
            dux * (k1 + k4 * uy + k6 * uz + k7 * uy * uz), duy * (k2 + k5 * uz + k4 * ux + k7 * uz * ux),
            duz * (k3 + k6 * ux + k5 * uy + k7 * ux * uy)};
}

MASON_INLINE float noise(float x, float y, float z) { return noise_at(x, y, z).value; }

// The curl of three such fields: particles swirl without bunching up or thinning out.
MASON_INLINE void curl(float x, float y, float z, float& cx, float& cy, float& cz) {
    const NoiseSample a = noise_at(x, y, z);
    const NoiseSample b = noise_at(x + 31.416F, y + 17.123F, z + 5.927F);
    const NoiseSample c = noise_at(x + -11.31F, y + 47.21F, z + 23.71F);
    cx = c.dy - b.dz;
    cy = a.dz - c.dx;
    cz = b.dx - a.dy;
}

}  // namespace mason::particles
