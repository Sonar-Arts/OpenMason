// Ray against an axis-aligned box: the one slab test behind cp_ray_boxes and ce_query_ray. Engine internal.
#pragma once

#include <algorithm>
#include <cmath>
#include <limits>

namespace cenda {

// The smallest t >= 0 at which origin + t * direction is inside [lo, hi] (0 when the origin already
// is) into *t; false when the ray misses. The direction is not normalised: t is in units of it. An
// axis whose direction component is below 1e-6 in magnitude is a test on the origin alone.
inline bool ray_box_entry(const double origin[3], const double direction[3], const double lo[3], const double hi[3],
                          double* t) {
    double t_min = 0.0;
    double t_max = std::numeric_limits<double>::max();
    for (int a = 0; a < 3; ++a) {
        if (std::fabs(direction[a]) < 1e-6) {
            if (origin[a] < lo[a] || origin[a] > hi[a]) {
                return false;
            }
            continue;
        }
        const double t1 = (lo[a] - origin[a]) / direction[a];
        const double t2 = (hi[a] - origin[a]) / direction[a];
        t_min = std::max(t_min, std::min(t1, t2));
        t_max = std::min(t_max, std::max(t1, t2));
        if (t_min > t_max) {
            return false;
        }
    }
    *t = t_min;
    return true;
}

} // namespace cenda
