// Mason atmosphere (matm_fog_*): the fog model in closed form, without GL (the ground fog: fog_ground.cpp). The same arithmetic as
// the engine's /shaders/atmosphere/fog.glsl, which reads the block packed here: keep the two in
// step (ctest `atmosphere` checks the closed form against a numeric integral, and the engine's
// GL test checks the shader against matm_fog_eval).

#include "atmosphere_internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace mason::atmosphere {

namespace {

float mix(float a, float b, float t) { return a * (1.0f - t) + b * t; }

// The antiderivative of a layer's density profile over height y above its base (density 1 there):
// exp(-k_above y) above, exp(k_below y) below.
float profile(float y, float k_above, float k_below) {
    return y >= 0.0f ? (1.0f - std::exp(-k_above * y)) / k_above : (std::exp(k_below * y) - 1.0f) / k_below;
}

float density_at(float y, float k_above, float k_below) {
    return std::exp(y >= 0.0f ? -k_above * y : k_below * y);
}

// Optical depth of one layer (a block row) along a ray that starts y0 above the eye, climbs dy
// and is `len` long.
float layer_depth(const float* layer, float y0, float dy, float len) {
    if (layer[0] <= 0.0f) return 0.0f;
    float ya = layer[1] + y0;
    float yb = ya + dy;
    float mean = std::fabs(dy) > 0.01f
                     ? (profile(yb, layer[2], layer[3]) - profile(ya, layer[2], layer[3])) / dy
                     : density_at(0.5f * (ya + yb), layer[2], layer[3]);
    return layer[0] * len * mean;
}

struct Ray {
    float y0;   // height above the eye where the layers begin
    float dy;   // climb over the part inside them
    float len;  // its length
};

bool layer_ray(const float* block, const float to[3], float dist, Ray& ray) {
    float start = row(block, kRowEye)[3];
    if (dist <= start) return false;
    float skip = start / dist;
    ray.y0 = to[1] * skip;
    ray.dy = to[1] - ray.y0;
    ray.len = dist - start;
    return true;
}

float layers_transmittance(const float* block, const float to[3], float dist) {
    Ray ray{};
    if (!layer_ray(block, to, dist, ray)) return 1.0f;
    const float* limit = row(block, kRowLayerLimit);
    float t = std::max(std::exp(-layer_depth(row(block, kRowLayerA), ray.y0, ray.dy, ray.len)), limit[0]);
    t *= std::max(std::exp(-layer_depth(row(block, kRowLayerB), ray.y0, ray.dy, ray.len)), limit[1]);
    return t;
}

float far_dissolve(const float* block, const float to[3]) {
    const float* d = row(block, kRowDistance);
    if (d[1] <= d[0]) return 0.0f;
    float measure = d[2] > 0.5f ? std::sqrt(to[0] * to[0] + to[1] * to[1] + to[2] * to[2])
                                : std::sqrt(to[0] * to[0] + to[2] * to[2]);
    return smoothstep(d[0], d[1], measure);
}

float sunset_height(const float* block, float flat_x, float flat_z) {
    const float* sun_flat = row(block, kRowSunFlat);
    return mix(kSunsetHeightAway, kSunsetHeightSun, 0.5f + 0.5f * (flat_x * sun_flat[0] + flat_z * sun_flat[1]));
}

// The sky's colour at the horizon behind eye + to: `clear` with the evening gold, the Earth's
// shadow and the sun's aureole on it (fog.glsl masonFogHorizonFrom).
void horizon_color(const float* block, const float clear[3], const float to[3], float out[3]) {
    float len = std::max(std::sqrt(to[0] * to[0] + to[1] * to[1] + to[2] * to[2]), 1e-4f);
    float dir[3] = {to[0] / len, to[1] / len, to[2] / len};
    float flat_len = std::max(std::sqrt(to[0] * to[0] + to[2] * to[2]), 1e-4f);
    float flat_x = to[0] / flat_len, flat_z = to[2] / flat_len;
    const float* sun_flat = row(block, kRowSunFlat);
    const float* gold = row(block, kRowSunsetGold);
    std::memcpy(out, clear, 3 * sizeof(float));
    float strength = gold[3];
    if (strength > 0.0f) {
        float coverage = row(block, kRowSun)[3];
        float from_sun = 0.5f - 0.5f * (dir[0] * sun_flat[0] + dir[2] * sun_flat[1]);
        float around = sunset_around(coverage, from_sun);
        float h = sunset_height(block, flat_x, flat_z);
        float up = std::max(dir[1], 0.0f);
        float weight = strength * around * std::exp(-up / h);
        if (weight > 0.0f) {
            float t = std::clamp(up / h, 0.0f, 1.0f);
            for (int i = 0; i < 3; i++) {
                float tint = gold[i] / std::max(strength * kSunsetGoldLow[i], 1e-4f);
                float g = mix(kSunsetGoldLow[i], kSunsetGoldHigh[i], t) * tint;
                out[i] = mix(out[i], g, weight);
            }
        }
    }
    float band = sun_flat[2];
    if (band > 0.0f) {
        const float* shadow = row(block, kRowEarthShadow);
        float opposite = std::max(-(flat_x * sun_flat[0] + flat_z * sun_flat[1]), 0.0f);
        float in_shadow = smoothstep(-0.06f, 0.06f, sun_flat[3] * opposite) * smoothstep(0.0f, 0.3f, opposite);
        for (int i = 0; i < 3; i++) out[i] = mix(out[i], shadow[i], in_shadow * band * 0.85f);
    }
    const float* sun = row(block, kRowSun);
    const float* aureole = row(block, kRowAureole);
    float sun_dot = flat_x * sun[0] + flat_z * sun[2];
    float glow = std::exp(-std::pow(std::max(1.0f - sun_dot, 0.0f) / row(block, kRowEarthShadow)[3], 1.5f));
    for (int i = 0; i < 3; i++) out[i] += aureole[i] * glow;
}

}  // namespace

int32_t check_fog_settings(const matm_fog_settings* s) {
    if (s == nullptr) return bad("null fog settings");
    for (const matm_fog_layer& l : s->layers) {
        if (!(l.density >= 0.0f) || !std::isfinite(l.density)) return bad("a layer's density must be >= 0");
        if (!std::isfinite(l.base_height)) return bad("a layer's base_height must be finite");
        if (!(l.falloff_above > 0.0f) || !std::isfinite(l.falloff_above)) return bad("a layer's falloff_above must be > 0");
        if (!(l.falloff_below > 0.0f) || !std::isfinite(l.falloff_below)) return bad("a layer's falloff_below must be > 0");
        if (!(l.max_opacity >= 0.0f && l.max_opacity <= 1.0f)) return bad("a layer's max_opacity must be 0..1");
    }
    if (!finite3(s->haze_tint)) return bad("haze_tint must be finite");
    if (!(s->start_distance >= 0.0f) || !std::isfinite(s->start_distance)) return bad("start_distance must be >= 0");
    const matm_fog_ground& g = s->ground;
    if (!(g.density >= 0.0f) || !std::isfinite(g.density)) return bad("the ground fog's density must be >= 0");
    if (!(g.depth > 0.0f) || !std::isfinite(g.depth)) return bad("the ground fog's depth must be > 0");
    if (!(g.below > 0.0f) || !std::isfinite(g.below)) return bad("the ground fog's below must be > 0");
    if (!(g.haze >= 0.0f) || !std::isfinite(g.haze)) return bad("the ground fog's haze must be >= 0");
    return MATM_OK;
}

int32_t check_fog_frame(const matm_fog_frame* f) {
    if (f == nullptr) return bad("null fog frame");
    if (!finite3(f->eye) || !std::isfinite(f->eye_height)) return bad("the eye must be finite");
    if (!std::isfinite(f->distance_start) || !std::isfinite(f->distance_end)) return bad("the fog distances must be finite");
    if (!(f->exposure > 0.0f) || !std::isfinite(f->exposure)) return bad("exposure must be > 0");
    if ((f->flags & ~(MATM_FOG_SPHERICAL | MATM_FOG_SCENE_MIX)) != 0) return bad("unknown fog flags");
    if (!finite3(f->color) || !finite3(f->sun_direction) || !finite3(f->sunset_gold) || !finite3(f->earth_shadow)
        || !finite3(f->aureole) || !finite3(f->medium_color)) {
        return bad("a fog colour or direction is not finite");
    }
    if (!(f->haze_scale >= 0.0f) || !std::isfinite(f->haze_scale)) return bad("haze_scale must be >= 0");
    if (!std::isfinite(f->sunset_coverage) || !std::isfinite(f->twilight_band) || !std::isfinite(f->earth_shadow_height)) {
        return bad("a twilight value is not finite");
    }
    if (!(f->aureole_width > 0.0f) || !std::isfinite(f->aureole_width)) return bad("aureole_width must be > 0");
    if (!(f->medium_density >= 0.0f) || !std::isfinite(f->medium_density)) return bad("medium_density must be >= 0");
    if (!(f->medium_depth >= 0.0f) || !std::isfinite(f->medium_depth)) return bad("medium_depth must be >= 0");
    if (f->tone_mapper < 0 || f->tone_mapper > 1) return bad("tone_mapper must be 0 (ACES) or 1 (AgX)");
    if (!std::isfinite(f->eye_x) || !std::isfinite(f->eye_z)) return bad("the eye must be finite");
    if (!finite3(f->ground_color)) return bad("ground_color must be finite");
    if (!(f->ground_strength >= 0.0f) || !std::isfinite(f->ground_strength)) return bad("ground_strength must be >= 0");
    return MATM_OK;
}

void pack_fog_block(const matm_fog_settings& s, const matm_fog_frame& f, const matm_fog_map* map,
                    float out[MATM_FOG_BLOCK_FLOATS]) {
    std::memset(out, 0, MATM_FOG_BLOCK_FLOATS * sizeof(float));
    float* eye = row(out, kRowEye);
    std::memcpy(eye, f.eye, 3 * sizeof(float));
    eye[3] = s.start_distance;
    float* distance = row(out, kRowDistance);
    distance[0] = f.distance_start;
    distance[1] = f.distance_end;
    distance[2] = (f.flags & MATM_FOG_SPHERICAL) != 0 ? 1.0f : 0.0f;
    distance[3] = f.exposure;
    float* color = row(out, kRowColor);
    std::memcpy(color, f.color, 3 * sizeof(float));
    color[3] = (f.flags & MATM_FOG_SCENE_MIX) != 0 ? 0.0f : 1.0f;
    bool any_layer = false;
    for (int i = 0; i < MATM_FOG_LAYERS; i++) {
        const matm_fog_layer& l = s.layers[i];
        float* r = row(out, i == 0 ? kRowLayerA : kRowLayerB);
        r[0] = l.density * f.haze_scale;
        r[1] = f.eye_height - l.base_height;
        r[2] = l.falloff_above;
        r[3] = l.falloff_below;
        row(out, kRowLayerLimit)[i] = 1.0f - l.max_opacity;
        if (r[0] > 0.0f && l.max_opacity > 0.0f) {
            any_layer = true;
        } else {
            r[0] = 0.0f;
        }
    }
    row(out, kRowLayerLimit)[2] = any_layer ? 1.0f : 0.0f;
    row(out, kRowLayerLimit)[3] = any_layer || f.medium_density > 0.0f ? 1.0f : 0.0f;
    std::memcpy(row(out, kRowHazeTint), s.haze_tint, 3 * sizeof(float));
    float* sun = row(out, kRowSun);
    std::memcpy(sun, f.sun_direction, 3 * sizeof(float));
    sun[3] = f.sunset_coverage;
    float* sun_flat = row(out, kRowSunFlat);
    float flat = std::hypot(f.sun_direction[0], f.sun_direction[2]);
    sun_flat[0] = flat > 1e-4f ? f.sun_direction[0] / flat : 1.0f;
    sun_flat[1] = flat > 1e-4f ? f.sun_direction[2] / flat : 0.0f;
    sun_flat[2] = f.twilight_band;
    sun_flat[3] = f.earth_shadow_height;
    float* gold = row(out, kRowSunsetGold);
    std::memcpy(gold, f.sunset_gold, 3 * sizeof(float));
    gold[3] = std::max(f.sunset_gold[0], std::max(f.sunset_gold[1], f.sunset_gold[2]));
    float* shadow = row(out, kRowEarthShadow);
    std::memcpy(shadow, f.earth_shadow, 3 * sizeof(float));
    shadow[3] = f.aureole_width;
    std::memcpy(row(out, kRowAureole), f.aureole, 3 * sizeof(float));
    float* medium = row(out, kRowMedium);
    std::memcpy(medium, f.medium_color, 3 * sizeof(float));
    medium[3] = f.medium_density;
    // The medium over the sky: every sky ray crosses its whole depth.
    float veil = std::exp(-f.medium_density * f.medium_depth);
    float* sky_veil = row(out, kRowSkyVeil);
    for (int i = 0; i < 3; i++) sky_veil[i] = f.medium_color[i] * (1.0f - veil);
    sky_veil[3] = veil;
    row(out, kRowMediumDepth)[0] = f.medium_depth;
    row(out, kRowMediumDepth)[1] = static_cast<float>(f.tone_mapper);
    if (map != nullptr) pack_ground(s.ground, f, *map, out);
}

}  // namespace mason::atmosphere

using namespace mason::atmosphere;

extern "C" {

int32_t matm_fog_settings_default(matm_fog_settings* out) {
    clear_error();
    if (out == nullptr) return bad("null out");
    *out = matm_fog_settings{};
    for (matm_fog_layer& l : out->layers) {
        l.density = 0.0f;
        l.base_height = 64.0f;
        l.falloff_above = 1.0f / 64.0f;
        l.falloff_below = 1.0f / 16.0f;
        l.max_opacity = 1.0f;
    }
    out->haze_tint[0] = out->haze_tint[1] = out->haze_tint[2] = 1.0f;
    out->start_distance = 0.0f;
    out->ground.depth = 8.0f;
    out->ground.below = 4.0f;
    return MATM_OK;
}

int32_t matm_fog_block(const matm_fog_settings* settings, const matm_fog_frame* frame, const matm_fog_map* map,
                       float out[MATM_FOG_BLOCK_FLOATS]) {
    clear_error();
    if (int32_t r = check_fog_settings(settings); r != MATM_OK) return r;
    if (int32_t r = check_fog_frame(frame); r != MATM_OK) return r;
    if (out == nullptr) return bad("null out");
    pack_fog_block(*settings, *frame, map, out);
    return MATM_OK;
}

int32_t matm_fog_eval(const matm_fog_settings* settings, const matm_fog_frame* frame, const float to_point[3],
                      float* out_transmittance, float out_light[3]) {
    clear_error();
    if (int32_t r = check_fog_settings(settings); r != MATM_OK) return r;
    if (int32_t r = check_fog_frame(frame); r != MATM_OK) return r;
    if (to_point == nullptr || out_transmittance == nullptr || out_light == nullptr) return bad("null argument");
    if (!finite3(to_point)) return bad("to_point must be finite");
    float block[MATM_FOG_BLOCK_FLOATS];
    pack_fog_block(*settings, *frame, nullptr, block);
    float dist = std::sqrt(to_point[0] * to_point[0] + to_point[1] * to_point[1] + to_point[2] * to_point[2]);
    float far = far_dissolve(block, to_point);
    const float* medium = row(block, kRowMedium);
    float t_medium = medium[3] > 0.0f ? std::exp(-medium[3] * std::min(dist, row(block, kRowMediumDepth)[0])) : 1.0f;
    float t_layers = row(block, kRowLayerLimit)[2] > 0.5f ? layers_transmittance(block, to_point, dist) : 1.0f;
    float a_layers = 1.0f - t_layers, a_medium = 1.0f - t_medium;
    float transmittance = 1.0f;
    float light[3] = {0.0f, 0.0f, 0.0f};
    if (far > 0.0f || a_layers + a_medium > 0.0f) {
        float horizon[3];
        horizon_color(block, row(block, kRowColor), to_point, horizon);
        if (a_layers + a_medium > 0.0f) {
            const float* tint = row(block, kRowHazeTint);
            transmittance = t_layers * t_medium;
            for (int i = 0; i < 3; i++) {
                float air = (medium[i] * a_medium + horizon[i] * tint[i] * a_layers) / (a_layers + a_medium);
                light[i] = air * (1.0f - transmittance);
            }
        }
        if (far > 0.0f) {
            const float* veil = row(block, kRowSkyVeil);
            transmittance *= 1.0f - far;
            for (int i = 0; i < 3; i++) light[i] = mix(light[i], horizon[i] * veil[3] + veil[i], far);
        }
    }
    *out_transmittance = transmittance;
    std::memcpy(out_light, light, sizeof(light));
    return MATM_OK;
}

float matm_fog_layer_depth(const matm_fog_settings* settings, const matm_fog_frame* frame, const float to_point[3]) {
    clear_error();
    if (check_fog_settings(settings) != MATM_OK || check_fog_frame(frame) != MATM_OK) return -1.0f;
    if (to_point == nullptr || !finite3(to_point)) {
        bad("to_point must be finite");
        return -1.0f;
    }
    float block[MATM_FOG_BLOCK_FLOATS];
    pack_fog_block(*settings, *frame, nullptr, block);
    float dist = std::sqrt(to_point[0] * to_point[0] + to_point[1] * to_point[1] + to_point[2] * to_point[2]);
    Ray ray{};
    if (!layer_ray(block, to_point, dist, ray)) return 0.0f;
    return layer_depth(row(block, kRowLayerA), ray.y0, ray.dy, ray.len)
           + layer_depth(row(block, kRowLayerB), ray.y0, ray.dy, ray.len);
}

}  // extern "C"
