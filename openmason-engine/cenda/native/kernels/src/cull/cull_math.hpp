// The rules of Mason's GPU culling that need no GL.
#pragma once

#include <cstdint>

namespace mason::cull {

// What the early round draws of a region, and what the late round may assume it drew.
constexpr int32_t kDrewNothing = 0;
constexpr int32_t kDrewFrustum = 1;
constexpr int32_t kDrewHistory = 2;

// The history describes the list it was recorded over, and no other.
constexpr int32_t early_rule(int32_t history_version, int32_t list_version) {
    return history_version == list_version ? kDrewHistory : kDrewFrustum;
}

// The early round's own rule when it ran in this pass over the same list, else nothing: the late round
// then draws every visible mesh. Twice is harmless, never is a hole.
constexpr int32_t late_rule(int64_t early_epoch, int64_t epoch, int32_t early_version, int32_t list_version,
                            int32_t early) {
    return early_epoch == epoch && early_version == list_version ? early : kDrewNothing;
}

}  // namespace mason::cull
