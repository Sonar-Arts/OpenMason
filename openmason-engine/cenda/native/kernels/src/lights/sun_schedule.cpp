// Mason lights (mlt_sun): when each sun-shadow cascade re-renders. GL-free.
//
// Ported operation for operation from Stonebreak's ShadowMapRenderer (renderShadowPass /
// computeUpdateMask), whose vector math was JOML's without FMA: a dot product is
// x*x' + (y*y' + z*z'), a length sqrt(x*x + (y*y + z*z)).

#include "lights_internal.hpp"

#include <algorithm>
#include <new>

using namespace mason::lights;

struct mlt_sun {
    mlt_sun_settings settings{};
    float key[3] = {0.0f, 0.0f, 0.0f};  // last normalized key direction (zero before the first frame)
    bool full = true;
    int64_t frame = 0;
    double last_anchor[MLT_MAX_CASCADES][3] = {};
    float last_forward[MLT_MAX_CASCADES][3] = {};
};

namespace {

int32_t check(const mlt_sun_settings* s) {
    if (s == nullptr) return bad("null settings");
    if (s->cascades < 1 || s->cascades > MLT_MAX_CASCADES)
        return bad("cascades must be 1.." + std::to_string(MLT_MAX_CASCADES));
    for (int32_t i = 0; i < s->cascades; i++) {
        if (s->interval[i] < 1) return bad("interval must be >= 1");
        if (s->phase[i] < 0 || s->phase[i] >= s->interval[i]) return bad("phase must be 0..interval-1");
    }
    if (!(s->stale_move_fraction >= 0.0f) || !(s->stale_move_min >= 0.0f)) return bad("stale moves must be >= 0");
    if (!(s->stale_turn_dot >= -1.0f && s->stale_turn_dot <= 1.0f)) return bad("stale_turn_dot must be -1..1");
    if (!std::isfinite(s->fade_start) || !(s->fade_range > 0.0f) || !std::isfinite(s->fade_range))
        return bad("fade_range must be > 0");
    if (!(s->key_jump_dot >= -1.0f && s->key_jump_dot <= 1.0f)) return bad("key_jump_dot must be -1..1");
    return MLT_OK;
}

// JOML Vector3f arithmetic without FMA.
float dot3(const float a[3], float x, float y, float z) { return a[0] * x + (a[1] * y + a[2] * z); }
float length_sq3(float x, float y, float z) { return x * x + (y * y + z * z); }
float sqrt_f(float r) { return static_cast<float>(std::sqrt(static_cast<double>(r))); }

}  // namespace

extern "C" {

int32_t mlt_sun_settings_default(mlt_sun_settings* out) {
    clear_error();
    if (out == nullptr) return bad("null out");
    *out = mlt_sun_settings{};
    out->cascades = 3;
    const int32_t interval[3] = {1, 2, 4};
    const int32_t phase[3] = {0, 1, 2};
    for (int i = 0; i < 3; i++) {
        out->interval[i] = interval[i];
        out->phase[i] = phase[i];
    }
    out->interval[3] = 1;
    out->stale_move_fraction = 0.05f;
    out->stale_move_min = 1.0f;
    out->stale_turn_dot = 0.999f;
    out->fade_start = 0.02f;
    out->fade_range = 0.10f;
    out->key_jump_dot = 0.99f;
    return MLT_OK;
}

mlt_sun* mlt_sun_create(const mlt_sun_settings* settings) {
    clear_error();
    if (check(settings) != MLT_OK) return nullptr;
    mlt_sun* sun = new (std::nothrow) mlt_sun();
    if (sun == nullptr) {
        set_error("out of memory");
        return nullptr;
    }
    sun->settings = *settings;
    for (auto& f : sun->last_forward) {
        f[0] = 0.0f;
        f[1] = 0.0f;
        f[2] = -1.0f;
    }
    return sun;
}

int32_t mlt_sun_schedule(mlt_sun* sun, const mlt_sun_frame* frame, mlt_sun_plan* out) {
    clear_error();
    if (sun == nullptr || frame == nullptr || out == nullptr) return bad("null argument");
    if (!finite3(frame->key_direction) || !finite3(frame->forward) || !finite3(frame->anchor))
        return bad("non-finite frame");
    const mlt_sun_settings& s = sun->settings;
    mlt_sun_plan plan{};
    if (frame->enabled == 0) {
        sun->full = true;  // the map's contents go stale while the pass is off
        *out = plan;
        return MLT_OK;
    }
    const float* k = frame->key_direction;
    float fade = std::clamp((k[1] - s.fade_start) / s.fade_range, 0.0f, 1.0f);
    if (fade <= 0.0f) {
        sun->full = true;  // the key light is below the horizon
        *out = plan;
        return MLT_OK;
    }
    if (frame->settings_changed != 0) sun->full = true;
    // The light only creeps between frames, except when the key light hands over from the sun to
    // the moon: then every cascade is from the wrong side.
    float length = sqrt_f(length_sq3(k[0], k[1], k[2]));
    if (dot3(sun->key, k[0], k[1], k[2]) < s.key_jump_dot * length) sun->full = true;
    float inv = 1.0f / sqrt_f(length_sq3(k[0], k[1], k[2]));
    sun->key[0] = k[0] * inv;
    sun->key[1] = k[1] * inv;
    sun->key[2] = k[2] * inv;

    plan.active = 1;
    plan.fade = fade;
    plan.full = sun->full ? 1 : 0;
    const float* f = frame->forward;
    const double* a = frame->anchor;
    for (int32_t i = 0; i < s.cascades; i++) {
        bool update;
        if (sun->full || sun->frame % s.interval[i] == s.phase[i]) {
            update = true;
        } else {
            double dx = sun->last_anchor[i][0] - a[0];
            double dy = sun->last_anchor[i][1] - a[1];
            double dz = sun->last_anchor[i][2] - a[2];
            float moved = static_cast<float>(std::sqrt(dx * dx + (dy * dy + dz * dz)));
            float turned = dot3(sun->last_forward[i], f[0], f[1], f[2]);
            update = moved > std::max(s.stale_move_min, frame->radius[i] * s.stale_move_fraction)
                  || turned < s.stale_turn_dot;
        }
        plan.update[i] = update ? 1 : 0;
        if (update) {
            for (int c = 0; c < 3; c++) {
                sun->last_anchor[i][c] = a[c];
                sun->last_forward[i][c] = f[c];
            }
        }
    }
    sun->full = false;
    sun->frame++;
    *out = plan;
    return MLT_OK;
}

void mlt_sun_invalidate(mlt_sun* sun) {
    if (sun != nullptr) sun->full = true;
}

void mlt_sun_destroy(mlt_sun* sun) { delete sun; }

}  // extern "C"
