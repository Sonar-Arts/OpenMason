// Cardinal facing (cn_facing_*, nav.h): the engine's one table of horizontal facings for a model whose
// front is -Z. A facing's id is its quarter-turn count; see the header for the table and the conventions.
// Java mirror: engine-core com.openmason.engine.model.Facing (FacingNativeParityTest).

#include "cenda/nav.h"

#include <cmath>
#include <limits>

namespace {

constexpr int32_t kStepX[CN_FACING_COUNT] = {0, -1, 0, 1};  // NORTH, WEST, SOUTH, EAST
constexpr int32_t kStepZ[CN_FACING_COUNT] = {-1, 0, 1, 0};

bool valid(int32_t facing) {
    return facing >= 0 && facing < CN_FACING_COUNT;
}

} // namespace

extern "C" {

int32_t cn_facing_step(int32_t facing, int32_t* out_dx, int32_t* out_dz) {
    if (!valid(facing) || out_dx == nullptr || out_dz == nullptr) return CN_ERR_ARG;
    *out_dx = kStepX[facing];
    *out_dz = kStepZ[facing];
    return CN_OK;
}

int32_t cn_facing_quarter_turns(int32_t facing) {
    return valid(facing) ? facing : CN_ERR_ARG;
}

int32_t cn_facing_of_quarter_turns(int32_t quarter_turns) {
    const int32_t t = quarter_turns % CN_FACING_COUNT;
    return t < 0 ? t + CN_FACING_COUNT : t;
}

int32_t cn_facing_opposite(int32_t facing) {
    return valid(facing) ? (facing + 2) % CN_FACING_COUNT : CN_ERR_ARG;
}

float cn_facing_yaw(int32_t facing) {
    return valid(facing) ? 90.0f * static_cast<float>(facing) : std::numeric_limits<float>::quiet_NaN();
}

int32_t cn_facing_from_look(float dx, float dz) {
    if (std::fabs(dx) > std::fabs(dz)) return dx > 0.0f ? CN_FACING_EAST : CN_FACING_WEST;
    return dz > 0.0f ? CN_FACING_SOUTH : CN_FACING_NORTH;
}

int32_t cn_facing_from_camera_yaw(float yaw_degrees) {
    const double r = static_cast<double>(yaw_degrees) * 0.017453292519943295;  // Java Math.toRadians
    return cn_facing_from_look(static_cast<float>(std::cos(r)), static_cast<float>(std::sin(r)));
}

} // extern "C"
