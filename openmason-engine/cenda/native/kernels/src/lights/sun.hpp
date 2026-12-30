// The sun cascades' state (mlt_sun): when each was refreshed last (sun_schedule.cpp) and what it covers (sun_fit.cpp).
#pragma once

#include "mason/lights.h"

#include <cstdint>

namespace mason::lights {

// A cascade's volume in the render space it was fitted in.
struct SunVolume {
    float rotation[9] = {};      // world axes to light axes, column-major; the light looks along -Z
    float scale[3] = {};         // the box's diagonal ..
    float shift[3] = {};         // .. and translation: clip = light position * scale + shift
    int64_t origin[3] = {};      // the render origin of the fit
    double center[3] = {};       // world
    float radius = 0.0f, split_far = 0.0f, texel = 0.0f;
    bool fitted = false;
};

}  // namespace mason::lights

struct mlt_sun {
    mlt_sun_settings settings{};
    float key[3] = {0.0f, 0.0f, 0.0f};  // last normalized key direction (zero before the first frame)
    bool full = true;
    int64_t frame = 0;
    double last_anchor[MLT_MAX_CASCADES][3] = {};
    float last_forward[MLT_MAX_CASCADES][3] = {};
    bool due[MLT_MAX_CASCADES] = {};    // scheduled and not fitted yet
    mason::lights::SunVolume volume[MLT_MAX_CASCADES];
};
