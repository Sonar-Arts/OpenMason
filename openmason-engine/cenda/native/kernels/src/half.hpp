// 16-bit floats as Java's Float.floatToFloat16 makes them: to the nearest, ties to even.
#pragma once

#include <cstdint>
#include <cstring>

namespace mason {

inline uint16_t float_to_half(float f) {
    uint32_t x = 0;
    std::memcpy(&x, &f, 4);
    const uint32_t sign = (x >> 16) & 0x8000u;
    const uint32_t exp = (x >> 23) & 0xFFu;
    uint32_t mant = x & 0x7FFFFFu;
    if (exp == 0xFFu) {   // inf / NaN
        return static_cast<uint16_t>(sign | 0x7C00u | (mant != 0 ? (0x200u | (mant >> 13)) : 0u));
    }
    const int32_t e = static_cast<int32_t>(exp) - 127 + 15;
    if (e >= 31) return static_cast<uint16_t>(sign | 0x7C00u);   // overflow -> inf
    if (e <= 0) {
        if (e < -10) return static_cast<uint16_t>(sign);           // underflow -> signed zero
        mant |= 0x800000u;
        const auto shift = static_cast<uint32_t>(14 - e);
        uint32_t half = mant >> shift;
        const uint32_t rem = mant & ((1u << shift) - 1u);
        const uint32_t mid = 1u << (shift - 1);
        if (rem > mid || (rem == mid && (half & 1u) != 0)) ++half;
        return static_cast<uint16_t>(sign | half);
    }
    uint32_t half = (static_cast<uint32_t>(e) << 10) | (mant >> 13);
    const uint32_t rem = mant & 0x1FFFu;
    if (rem > 0x1000u || (rem == 0x1000u && (half & 1u) != 0)) ++half;   // may carry into the exponent: correct
    return static_cast<uint16_t>(sign | half);
}

}  // namespace mason
