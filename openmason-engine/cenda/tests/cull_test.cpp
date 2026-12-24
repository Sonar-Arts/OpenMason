// Mason GPU culling (mcl_*) without GL: the two rounds' bookkeeping, the pyramid's layout, the box test. (The kernels
// against these rules on a GPU: MmsHiZGlTest.)

#include "mason/cull.h"

#include "../native/kernels/src/cull/cull_math.hpp"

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

using namespace mason::cull;

void test_rounds_only_ever_err_toward_drawing() {
    CHECK(early_rule(5, 5) == kDrewHistory);
    CHECK(early_rule(-1, 5) == kDrewFrustum);  // no history
    CHECK(early_rule(4, 5) == kDrewFrustum);   // of another list
    CHECK(late_rule(9, 9, 5, 5, kDrewHistory) == kDrewHistory);
    CHECK(late_rule(9, 9, 5, 5, kDrewFrustum) == kDrewFrustum);
    CHECK(late_rule(8, 9, 5, 5, kDrewHistory) == kDrewNothing);  // the early round skipped the region
    CHECK(late_rule(9, 9, 5, 6, kDrewHistory) == kDrewNothing);  // the list changed in between
}

void test_pyramid() {
    CHECK(mcl_level_count(1, 1) == 1 && mcl_level_count(3, 2) == 2);
    CHECK(mcl_level_edge(1920, 0) == 960 && mcl_level_edge(1080, 1) == 270);
    CHECK(mcl_level_offset(1920, 1080, 0) == 0 && mcl_level_offset(1920, 1080, 1) == 960 * 540);
    // 3 x 3, odd edges: each texel is the farthest of what it covers.
    const std::vector<float> depth = {.1F, .2F, .3F, .4F, .5F, .6F, .7F, .8F, .9F};
    std::vector<float> out(static_cast<size_t>(mcl_level_offset(3, 3, mcl_level_count(3, 3))));
    CHECK(out.size() == 5 && mcl_reduce(depth.data(), 3, 3, out.data()) == MCL_OK);
    CHECK((out == std::vector<float>{.5F, .6F, .8F, .9F, .9F}));
    CHECK(mcl_reduce(nullptr, 3, 3, out.data()) == MCL_ERR_ARG);
}

void test_box_visible() {
    float planes[24] = {};
    for (int p = 0; p < 6; p++) planes[p * 4 + 3] = 1;  // everything inside
    planes[0] = 1;
    planes[3] = 0;  // x >= 0
    const float origin[3] = {0, 0, 0}, near_min[3] = {-2, 0, 0}, near_max[3] = {1, 1, 1}, far_max[3] = {-1, 1, 1};
    CHECK(mcl_box_visible(planes, origin, near_min, near_max) == 1);
    CHECK(mcl_box_visible(planes, origin, near_min, far_max) == 0);
    const float moved[3] = {5, 0, 0};
    CHECK(mcl_box_visible(planes, moved, near_min, far_max) == 1);  // the region's origin counts
}

void test_needs_gl() {
    CHECK(mcl_abi_version() == MCL_ABI_VERSION && sizeof(mcl_mesh) == 48);
    CHECK(mcl_create() == nullptr && std::strlen(mcl_last_error()) > 0);
    CHECK(mcl_begin_late(nullptr) == MCL_ERR_ARG);
    for (const char* name : {"frustum", "early", "late", "reduce", "seed"}) CHECK(mcl_kernel_source(name) != nullptr);
    CHECK(mcl_kernel_source("other") == nullptr);
    mcl_region* region = mcl_region_create();
    int64_t info[3] = {7, 7, 7};
    CHECK(mcl_region_info(region, info) == MCL_OK && info[0] == 0 && info[2] == 0);
    mcl_region_destroy(region);  // never culled: nothing of GL's to free
    mcl_destroy(nullptr);
}

}  // namespace

int main() {
    test_rounds_only_ever_err_toward_drawing();
    test_pyramid();
    test_box_visible();
    test_needs_gl();
    if (failures == 0) std::printf("cull: ok\n");
    return failures == 0 ? 0 : 1;
}
