// The Mason VRAM policy (mason/vram.h).

#include "mason/vram.h"

#include "../render/gl_api.hpp"

#include <algorithm>

namespace gl = cenda::gl;

namespace {

constexpr int64_t kKiB = 1024;
constexpr int64_t kMiB = 1024 * kKiB;
constexpr int64_t kGiB = 1024 * kMiB;

constexpr int64_t kMinimumCard = 6 * kGiB;
constexpr double kHeadroom = 0.10;
constexpr int64_t kStagingBytes = 8 * kMiB;

// Every arena grows and shrinks alike: x1.5 with an eighth to spare, given back under 40% use.
constexpr mvr_arena arena(int64_t vertex_bytes, int64_t index_bytes) {
    return mvr_arena{vertex_bytes, index_bytes, 1.5, 0.125, 0.4, 4, 1};
}

// First sizes: what the region of each kind holds at the median, so few grow and few waste.
constexpr mvr_arena kArenas[] = {
    arena(2 * kMiB, 64 * kKiB),     // MVR_CUBE_MESH: 131072 quads; a surface region holds 2-3 cubes a column
    arena(512 * kKiB, 24 * kKiB),   // MVR_CUBE_WATER: a whole ocean region
    arena(256 * kKiB, 96 * kKiB),   // MVR_CUBE_STAMP: a few flowers; forests and tundra grow
    arena(128 * kKiB, 48 * kKiB),   // MVR_LOD_TERRAIN: 109 KiB at the median, ~1 MiB at p90
    arena(16 * kKiB, 24 * kKiB),    // MVR_LOD_WATER: 2 KiB at the median, 15 KiB at p90
};

int64_t aligned(int64_t value, int32_t align) {
    const int64_t mask = static_cast<int64_t>(align) - 1;
    return (value + mask) & ~mask;
}

int64_t share(int64_t of, double fraction) { return static_cast<int64_t>(static_cast<double>(of) * fraction); }

}  // namespace

extern "C" {

int32_t mvr_abi_version(void) { return MVR_ABI_VERSION; }

int32_t mvr_pool_arena(int32_t pool, mvr_arena* out) {
    if (out == nullptr || pool < 0 || pool >= MVR_STAGING) return -1;
    *out = kArenas[pool];
    return 0;
}

int32_t mvr_plain_arena(mvr_arena* out) {
    if (out == nullptr) return -1;
    *out = mvr_arena{640 * kKiB, 48 * kKiB, 1.75, 0.25, 0.0, 4, 0};
    return 0;
}

int32_t mvr_budget_for(int64_t dedicated_bytes, mvr_budget* out) {
    if (out == nullptr) return -1;
    const bool known = dedicated_bytes > 0;
    // The rest of the card belongs to the system, the compositor and the driver.
    const int64_t device = (known ? dedicated_bytes : kMinimumCard) * 3 / 4;
    out->device_bytes = device;
    out->soft_bytes = share(device, 1.0 - kHeadroom);
    out->pool_bytes[MVR_CUBE_MESH] = share(device, 0.35);
    out->pool_bytes[MVR_CUBE_WATER] = share(device, 0.02);
    out->pool_bytes[MVR_CUBE_STAMP] = share(device, 0.08);
    // A card below the minimum gives up far terrain first.
    out->pool_bytes[MVR_LOD_TERRAIN] = share(device, known && dedicated_bytes < kMinimumCard ? 0.10 : 0.20);
    out->pool_bytes[MVR_LOD_WATER] = share(device, 0.02);
    out->pool_bytes[MVR_STAGING] = kStagingBytes;
    return 0;
}

int64_t mvr_detect(void) {
    if (!gl::loaded()) return 0;
    const gl::Api& g = gl::api();
    // An unknown name is an error, not a crash: start and end without one (a lost context never clears).
    for (int i = 0; i < 16 && g.glGetError() != gl::NO_ERROR_; i++) {
    }
    gl::GLint kib = 0;
    g.glGetIntegerv(0x9047, &kib);  // GL_NVX_gpu_memory_info: DEDICATED_VIDMEM
    return g.glGetError() == gl::NO_ERROR_ && kib > 0 ? static_cast<int64_t>(kib) * kKiB : 0;
}

int64_t mvr_grown(int64_t needed, int64_t capacity, double growth, double reserve, int32_t align) {
    return aligned(std::max(needed + share(needed, reserve), share(capacity, growth)), align);
}

int64_t mvr_grown_in_place(int64_t grown, int64_t capacity, int64_t length, double reserve, int32_t align) {
    return std::max(grown, aligned(capacity + length + share(length, reserve), align));
}

int64_t mvr_trimmed(int64_t used, int64_t capacity, int64_t initial, double trim, double reserve, int32_t align) {
    if (trim <= 0 || capacity <= initial || used > share(capacity, trim)) return -1;
    const int64_t target = std::max(initial, aligned(used + share(used, reserve), align));
    // At least a third back, or growing (x1.5) and shrinking would chase each other.
    return target * 3 > capacity * 2 ? -1 : target;
}

}  // extern "C"
