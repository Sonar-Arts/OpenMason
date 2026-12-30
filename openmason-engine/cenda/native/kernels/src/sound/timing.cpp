// Sounds that come later: on their way through the air, at an interval, at each stride (mason/sound.h).

#include "system.hpp"

#include <algorithm>
#include <cmath>

namespace {

using mason::sound::Emitter;
using mason::sound::fail;
using mason::sound::guarded;

constexpr double kSpeedOfSound = 343.0;  // blocks per second

constexpr float kFarthestStep = 1.5f;  // in one update; beyond it is a teleport or a correction
constexpr int32_t kGroundGrace = 4;    // a walking body is off the ground about half the time, as contact flickers
constexpr float kShortestStride = 0.4f;
constexpr float kSoftestStep = 0.15f, kLoudestStep = 0.4f;
constexpr float kStepBase = 0.12f, kStepPerBlock = 0.18f;

}  // namespace

extern "C" {

int32_t msnd_delay(msnd_system* s, double emitted, double distance, double merge, const char* name, float volume,
                   float pitch) {
    if (s == nullptr || name == nullptr) return fail(MSND_ERR_ARG, "no name");
    return guarded<int32_t>(MSND_ERR_ALLOC, [&] {
        const std::lock_guard lock(s->mutex);
        if (s->mixer == nullptr) return 0;
        const double at = emitted + std::max(0.0, distance) / kSpeedOfSound;
        const auto same = std::ranges::find_if(s->delayed, [&](const auto& d) { return std::abs(d.at - at) < merge; });
        if (same == s->delayed.end()) s->delayed.push_back({at, name, volume, pitch});
        else if (volume > same->volume) *same = {at, name, volume, pitch};
        return static_cast<int32_t>(s->delayed.size());
    });
}

int32_t msnd_delay_due(msnd_system* s, double now) {
    if (s == nullptr) return 0;
    return guarded<int32_t>(0, [&] {
        const std::lock_guard lock(s->mutex);
        return static_cast<int32_t>(std::erase_if(s->delayed, [&](const auto& d) {
            if (!(d.at <= now)) return false;
            s->ambient(d.name, d.volume, d.pitch);
            return true;
        }));
    });
}

int32_t msnd_delay_clear(msnd_system* s) {
    if (s == nullptr) return fail(MSND_ERR_ARG, "no system");
    const std::lock_guard lock(s->mutex);
    s->delayed.clear();
    return MSND_OK;
}

int32_t msnd_emitter_add(msnd_system* s, const char* name, float x, float y, float z, float interval, float volume) {
    if (s == nullptr || name == nullptr) return fail(MSND_ERR_ARG, "no name");
    return guarded<int32_t>(MSND_ERR_ALLOC, [&] {
        const std::lock_guard lock(s->mutex);
        s->emitters.push_back({s->last_emitter + 1, name, x, y, z, interval, volume, 0});
        return ++s->last_emitter;
    });
}

int32_t msnd_emitter_remove(msnd_system* s, int32_t id) {
    if (s == nullptr) return 0;
    const std::lock_guard lock(s->mutex);
    return static_cast<int32_t>(std::erase_if(s->emitters, [&](const Emitter& e) { return e.id == id; }));
}

int32_t msnd_emitters_update(msnd_system* s, float seconds, double origin_x, double origin_y, double origin_z) {
    if (s == nullptr) return fail(MSND_ERR_ARG, "no system");
    return guarded<int32_t>(MSND_ERR_ALLOC, [&] {
        const std::lock_guard lock(s->mutex);
        for (Emitter& e : s->emitters) {
            e.timer += seconds;
            if (!(e.timer >= e.interval)) continue;
            e.timer = 0;
            s->play(e.name, MSND_BUS_SFX, MSND_SPATIAL, 0, e.volume, 1, static_cast<float>(double{e.x} - origin_x),
                    static_cast<float>(double{e.y} - origin_y), static_cast<float>(double{e.z} - origin_z));
        }
        return int32_t{MSND_OK};
    });
}

int32_t msnd_emitters(msnd_system* s, float* out, int32_t capacity) {
    if (s == nullptr) return 0;
    const std::lock_guard lock(s->mutex);
    const auto shown = std::min(s->emitters.size(), static_cast<size_t>(out != nullptr ? std::max(0, capacity) : 0));
    for (size_t i = 0; i < shown; i++) {
        out[i * 3] = s->emitters[i].x;
        out[i * 3 + 1] = s->emitters[i].y;
        out[i * 3 + 2] = s->emitters[i].z;
    }
    return static_cast<int32_t>(s->emitters.size());
}

float msnd_stride_length(float body_length) { return std::max(kShortestStride, body_length); }

float msnd_stride_volume(float standing_height) {
    return std::min(kLoudestStep, std::max(kSoftestStep, kStepPerBlock * standing_height + kStepBase));
}

int32_t msnd_stride_init(msnd_stride* stride, float length) {
    if (stride == nullptr) return fail(MSND_ERR_ARG, "no stride");
    *stride = {};
    stride->length = std::max(0.1f, length);
    return MSND_OK;
}

int32_t msnd_stride_update(msnd_stride* w, float x, float z, int32_t grounded, int32_t swimming) {
    if (w == nullptr) return 0;
    const float dx = x - w->last_x, dz = z - w->last_z;
    w->last_x = x;
    w->last_z = z;
    if (w->has_last == 0) {
        w->has_last = 1;
        return 0;
    }
    if (grounded != 0) w->grace = kGroundGrace;
    else if (w->grace > 0) w->grace--;
    // In the air or swimming: what is banked stays, so a hop in mid-stride goes on where it left off.
    if (w->grace <= 0 || swimming != 0) return 0;
    const float travelled = std::sqrt(dx * dx + dz * dz);
    if (travelled > kFarthestStep) return 0;
    w->since_step += travelled;
    if (w->since_step < w->length) return 0;
    w->since_step = 0;
    return 1;
}

}  // extern "C"
