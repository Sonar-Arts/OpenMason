#include "omformat/image.hpp"

#include <algorithm>
#include <cmath>

namespace cenda::omformat {

namespace {

float clamp01(float v) { return v < 0.f ? 0.f : (v > 1.f ? 1.f : v); }

// Half up, exact (never floor(v + 0.5f), which rounds 0.49999997 up).
unsigned char round_byte(float v) { return static_cast<unsigned char>(std::lround(v)); }

}  // namespace

void blend_over(std::span<unsigned char> under, std::span<const unsigned char> over, float opacity) {
    const float layer = clamp01(opacity);
    for (std::size_t i = 0; i + 3 < std::min(under.size(), over.size()); i += 4) {
        const float src_a = (static_cast<float>(over[i + 3]) / 255.0f) * layer;
        if (src_a <= 0.0f) continue;
        const float dst_a = static_cast<float>(under[i + 3]) / 255.0f;
        const float out_a = src_a + dst_a * (1.0f - src_a);
        if (out_a <= 0.0f) continue;
        for (std::size_t c = 0; c < 3; ++c) {
            const float src_c = static_cast<float>(over[i + c]) / 255.0f;
            const float dst_c = static_cast<float>(under[i + c]) / 255.0f;
            under[i + c] = round_byte(clamp01((src_c * src_a + dst_c * dst_a * (1.0f - src_a)) / out_a) * 255.0f);
        }
        under[i + 3] = round_byte(clamp01(out_a) * 255.0f);
    }
}

}  // namespace cenda::omformat
