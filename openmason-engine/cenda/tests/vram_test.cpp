// The VRAM policy (mvr_*): the numbers the arenas and budgets ship with, and the growth maths.

#include "mason/vram.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

namespace {

int failures = 0;

#define CHECK(cond)                                                                       \
    do {                                                                                  \
        if (!(cond)) {                                                                    \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                                   \
        }                                                                                 \
    } while (0)

constexpr int64_t kGiB = int64_t{1} << 30;

bool arena_is(int32_t pool, int64_t vertex_kib, int64_t index_kib) {
    mvr_arena a{};
    return mvr_pool_arena(pool, &a) == 0 && a.vertex_bytes == vertex_kib * 1024 && a.index_bytes == index_kib * 1024
           && a.growth == 1.5 && a.reserve == 0.125 && a.trim == 0.4 && a.align == 4 && a.sparse == 1;
}

void test_arenas() {
    CHECK(mvr_abi_version() == MVR_ABI_VERSION);
    CHECK(arena_is(MVR_CUBE_MESH, 2048, 64) && arena_is(MVR_CUBE_WATER, 512, 24) && arena_is(MVR_CUBE_STAMP, 256, 96));
    CHECK(arena_is(MVR_LOD_TERRAIN, 128, 48) && arena_is(MVR_LOD_WATER, 16, 24));
    mvr_arena a{};
    CHECK(mvr_pool_arena(MVR_STAGING, &a) != 0 && mvr_pool_arena(-1, &a) != 0 && mvr_pool_arena(0, nullptr) != 0);
    CHECK(mvr_plain_arena(&a) == 0 && a.vertex_bytes == 640 * 1024 && a.growth == 1.75 && a.trim == 0 && a.sparse == 0);
}

void test_budgets() {
    mvr_budget b{};
    CHECK(mvr_budget_for(8 * kGiB, &b) == 0 && b.device_bytes == 6 * kGiB);
    CHECK(b.pool_bytes[MVR_CUBE_MESH] == static_cast<int64_t>(6.0 * kGiB * 0.35));
    CHECK(b.pool_bytes[MVR_LOD_TERRAIN] == static_cast<int64_t>(6.0 * kGiB * 0.20));
    CHECK(b.pool_bytes[MVR_STAGING] == 8 << 20);
    CHECK(b.soft_bytes < b.device_bytes);
    // Unknown = the 6 GiB minimum; a smaller card keeps its own size and gives up far terrain.
    CHECK(mvr_budget_for(0, &b) == 0 && b.device_bytes == 6 * kGiB * 3 / 4);
    CHECK(mvr_budget_for(2 * kGiB, &b) == 0 && b.device_bytes == 2 * kGiB * 3 / 4);
    CHECK(b.pool_bytes[MVR_LOD_TERRAIN] == static_cast<int64_t>(1.5 * kGiB * 0.10));
    CHECK(mvr_detect() == 0);  // no GL here
}

void test_growth() {
    CHECK(mvr_grown(100, 1024, 2.0, 0.1, 1) == 2048);      // the factor wins
    CHECK(mvr_grown(1000, 100, 2.0, 0.1, 1) == 1100);      // the need plus reserve wins
    CHECK(mvr_grown(1000, 100, 2.0, 0.1, 64) % 64 == 0);
    CHECK(mvr_grown_in_place(30000, 20000, 11064, 0.125, 4) >= 20000 + 11064);
    CHECK(mvr_grown_in_place(50000, 20000, 1000, 0.125, 4) == 50000);
    CHECK(mvr_trimmed(3000, 10000, 1000, 0.4, 0.125, 4) == 3376);
    CHECK(mvr_trimmed(10, 10000, 1000, 0.4, 0.125, 4) == 1000);   // never below the first size
    CHECK(mvr_trimmed(5000, 10000, 1000, 0.4, 0.125, 4) == -1);   // well used
    CHECK(mvr_trimmed(650, 1000, 100, 0.7, 0.125, 4) == -1);      // too little to win
    CHECK(mvr_trimmed(100, 10000, 1000, 0, 0.125, 4) == -1);      // trimming off
}

}  // namespace

int main() {
    test_arenas();
    test_budgets();
    test_growth();
    if (failures == 0) std::printf("vram: ok\n");
    return failures == 0 ? 0 : 1;
}
