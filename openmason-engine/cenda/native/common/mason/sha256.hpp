// SHA-256 (FIPS 180-4) as lower-case hex: what the formats record of the files they name.
#pragma once

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>

// x86 processors since about 2017 have instructions for it, five times as fast.
#if defined(__x86_64__) || defined(_M_X64)
#define MASON_SHA256_X86 1
#include <immintrin.h>
#if defined(_MSC_VER) && !defined(__clang__)
#include <intrin.h>
#define MASON_SHA256_TARGET
#else
#include <cpuid.h>
#define MASON_SHA256_TARGET __attribute__((target("sha,sse4.1,ssse3")))
#endif
#endif

namespace mason {

namespace sha256_detail {

inline constexpr std::uint32_t kRound[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01,
    0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc,
    0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147,
    0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08,
    0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
    0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};

inline void block(std::array<std::uint32_t, 8>& h, const unsigned char* p) {
    std::uint32_t w[64];
    for (std::size_t i = 0; i < 16; i++) {
        const unsigned char* b = p + i * 4;
        w[i] = (std::uint32_t{b[0]} << 24U) | (std::uint32_t{b[1]} << 16U) | (std::uint32_t{b[2]} << 8U) | b[3];
    }
    for (std::size_t i = 16; i < 64; i++) {
        const std::uint32_t a = w[i - 15], b = w[i - 2];
        w[i] = w[i - 16] + (std::rotr(a, 7) ^ std::rotr(a, 18) ^ (a >> 3U)) + w[i - 7] + (std::rotr(b, 17) ^ std::rotr(b, 19) ^ (b >> 10U));
    }
    std::array<std::uint32_t, 8> v = h;
    for (std::size_t i = 0; i < 64; i++) {
        const std::uint32_t t1 = v[7] + (std::rotr(v[4], 6) ^ std::rotr(v[4], 11) ^ std::rotr(v[4], 25)) + ((v[4] & v[5]) ^ (~v[4] & v[6])) + kRound[i] + w[i];
        const std::uint32_t t2 = (std::rotr(v[0], 2) ^ std::rotr(v[0], 13) ^ std::rotr(v[0], 22)) + ((v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]));
        v = {t1 + t2, v[0], v[1], v[2], v[3] + t1, v[4], v[5], v[6]};
    }
    for (std::size_t i = 0; i < 8; i++) h[i] += v[i];
}

#ifdef MASON_SHA256_X86
inline bool has_instructions() {
    unsigned c = 0, b7 = 0;
#if defined(_MSC_VER) && !defined(__clang__)
    int r[4];
    __cpuid(r, 0);
    if (r[0] < 7) return false;
    __cpuid(r, 1);
    c = static_cast<unsigned>(r[2]);
    __cpuidex(r, 7, 0);
    b7 = static_cast<unsigned>(r[1]);
#else
    unsigned a = 0, b = 0, d = 0, c7 = 0;
    if (__get_cpuid(1, &a, &b, &c, &d) == 0 || __get_cpuid_count(7, 0, &a, &b7, &c7, &d) == 0) return false;
#endif
    return ((c >> 9U) & 1U) != 0 && ((c >> 19U) & 1U) != 0 && ((b7 >> 29U) & 1U) != 0;  // SSSE3, SSE4.1, SHA
}

MASON_SHA256_TARGET inline void blocks_x86(std::array<std::uint32_t, 8>& h, const unsigned char* p, std::size_t count) {
    const __m128i order = _mm_set_epi64x(0x0c0d0e0f08090a0bLL, 0x0405060700010203LL);
    // The instructions want the state as ABEF and CDGH.
    __m128i t = _mm_shuffle_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i*>(h.data())), 0xB1);
    __m128i s1 = _mm_shuffle_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i*>(h.data() + 4)), 0x1B);
    __m128i s0 = _mm_alignr_epi8(t, s1, 8);
    s1 = _mm_blend_epi16(s1, t, 0xF0);
    for (; count > 0; --count, p += 64) {
        const __m128i before0 = s0, before1 = s1;
        __m128i w[4];  // the last sixteen words
        for (int i = 0; i < 4; i++) w[i] = _mm_shuffle_epi8(_mm_loadu_si128(reinterpret_cast<const __m128i*>(p + i * 16)), order);
        for (std::size_t i = 0; i < 16; i++) {
            __m128i& now = w[i % 4];
            if (i >= 4) {
                const __m128i w1 = w[(i + 1) % 4], w2 = w[(i + 2) % 4], w3 = w[(i + 3) % 4];  // from old to new
                now = _mm_sha256msg2_epu32(_mm_add_epi32(_mm_sha256msg1_epu32(now, w1), _mm_alignr_epi8(w3, w2, 4)), w3);
            }
            const __m128i k = _mm_add_epi32(now, _mm_loadu_si128(reinterpret_cast<const __m128i*>(kRound + i * 4)));
            s1 = _mm_sha256rnds2_epu32(s1, s0, k);
            s0 = _mm_sha256rnds2_epu32(s0, s1, _mm_shuffle_epi32(k, 0x0E));
        }
        s0 = _mm_add_epi32(s0, before0);
        s1 = _mm_add_epi32(s1, before1);
    }
    t = _mm_shuffle_epi32(s0, 0x1B);
    s1 = _mm_shuffle_epi32(s1, 0xB1);
    _mm_storeu_si128(reinterpret_cast<__m128i*>(h.data()), _mm_blend_epi16(t, s1, 0xF0));
    _mm_storeu_si128(reinterpret_cast<__m128i*>(h.data() + 4), _mm_alignr_epi8(s1, t, 8));
}
#endif

inline void blocks(std::array<std::uint32_t, 8>& h, const unsigned char* p, std::size_t count) {
#ifdef MASON_SHA256_X86
    static const bool fast = has_instructions();
    if (fast) return blocks_x86(h, p, count);
#endif
    for (; count > 0; --count, p += 64) block(h, p);
}

}  // namespace sha256_detail

inline std::string sha256(std::string_view data) {
    std::array<std::uint32_t, 8> h{0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    const auto* p = reinterpret_cast<const unsigned char*>(data.data());
    const std::size_t whole = data.size() / 64, left = data.size() % 64;
    sha256_detail::blocks(h, p, whole);
    p += whole * 64;
    unsigned char tail[128] = {};
    if (left > 0) std::memcpy(tail, p, left);
    tail[left] = 0x80;
    const std::size_t end = left < 56 ? 64 : 128;
    const std::uint64_t bits = static_cast<std::uint64_t>(data.size()) * 8;
    for (std::size_t i = 0; i < 8; i++) tail[end - 1 - i] = static_cast<unsigned char>(bits >> (8 * i));
    sha256_detail::blocks(h, tail, end / 64);
    std::string out;
    out.reserve(64);
    for (const std::uint32_t word : h) for (int shift = 28; shift >= 0; shift -= 4) out += "0123456789abcdef"[(word >> static_cast<unsigned>(shift)) & 0xFU];
    return out;
}

}  // namespace mason

#ifdef MASON_SHA256_X86
#undef MASON_SHA256_X86
#undef MASON_SHA256_TARGET
#endif
