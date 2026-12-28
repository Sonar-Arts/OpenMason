// Mason lights (mlt_*): what its translation units share. The contract is include/mason/lights.h.
#pragma once

#include "mason/lights.h"

#include <cmath>
#include <cstdint>
#include <string>

namespace mason::lights {

void set_error(const std::string& text);
void clear_error();

// Records `text` and returns MLT_ERR_ARG: `return bad("null settings");`.
int32_t bad(const std::string& text);
// Records `text` and returns MLT_ERR_STATE.
int32_t out_of_order(const std::string& text);

// True when GL is loaded; otherwise records the error and returns false.
bool require_gl();

inline bool finite3(const float v[3]) {
    return std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]);
}
inline bool finite3(const double v[3]) {
    return std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]);
}

// The engine's render-space rule (Java RenderOrigin.relative): the whole part is subtracted in
// integers, so a coordinate keeps its fraction exactly at any distance from zero.
inline float render_coord(double world, int64_t origin) {
    double floored = std::floor(world);
    // Java's (long) cast saturates; doubles this large are integers anyway.
    int64_t whole = floored >= 9.2233720368547758e18 ? INT64_MAX
                  : floored < -9.2233720368547758e18 ? INT64_MIN
                  : static_cast<int64_t>(floored);
    double fraction = world - static_cast<double>(whole);
    return static_cast<float>(static_cast<double>(whole - origin) + fraction);
}

// The block's rows (vec4 each), as /shaders/lighting/point_lights.glsl declares them.
enum BlockRow {
    kRowHeader = 0,                       // ivec4: near count, far count, shadows, indirect
    kRowLook = 1,                         // soft cap, night ambient, day ambient, 0
    kRowNearPos = 2,                      // MLT_MAX_NEAR rows
    kRowNearColor = kRowNearPos + MLT_MAX_NEAR,
    kRowFarPos = kRowNearColor + MLT_MAX_NEAR,
    kRowFarColor = kRowFarPos + MLT_MAX_FAR,
    kRowFarCells = kRowFarColor + MLT_MAX_FAR,           // uvec4: one uint per grid cell
    kRowFarIndex = kRowFarCells + MLT_FAR_GRID_CELLS / 4,  // uvec4: one uint per far light
    kRowCount = kRowFarIndex + MLT_MAX_FAR / 4
};
static_assert(MLT_FAR_GRID_CELLS == MLT_FAR_GRID_X * MLT_FAR_GRID_Y * MLT_FAR_GRID_Z, "grid cells");
static_assert(MLT_FAR_GRID_CELLS % 4 == 0 && MLT_MAX_FAR % 4 == 0, "whole uvec4 rows");
static_assert(kRowCount == MLT_BLOCK_VEC4S, "block rows");

}  // namespace mason::lights
