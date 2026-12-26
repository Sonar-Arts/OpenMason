// Mason atmosphere (matm_sky_*): the sky's light by the sun's and the moon's place. No GL.
//
// A port of Stonebreak's SkyLight and SunsetFog (OpenMason #186), in the same order of operations so
// a game that moves onto it keeps the sky it had: its parity tests compare every field with frozen
// copies of the Java. The palette and the timings are the host's settings; the shapes the painted
// evening is drawn with are the engine's (painted_horizon.glsl, mirrored in atmosphere_internal.hpp).

#include "atmosphere_internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

// The Java binding marshals these by offset (com.openmason.engine.atmosphere): a layout change is an ABI change.
static_assert(sizeof(matm_sky_settings) == 1204);
static_assert(sizeof(matm_sky_state) == 256);
static_assert(sizeof(matm_sky_veil) == 40);

namespace mason::atmosphere {

namespace {

float lerp(float a, float b, float t) { return a + (b - a) * t; }

void lerp3(const float a[3], const float b[3], float t, float out[3]) {
    for (int i = 0; i < 3; i++) out[i] = lerp(a[i], b[i], t);
}

void scale3(const float v[3], float s, float out[3]) {
    for (int i = 0; i < 3; i++) out[i] = v[i] * s;
}

void copy3(const float v[3], float out[3]) { std::memcpy(out, v, 3 * sizeof(float)); }

float at(const matm_ramp& r, float x) { return smoothstep(r.from, r.to, x); }

float at(const matm_window& w, float x) { return at(w.rise, x) * (1.0f - at(w.fall, x)); }

bool valid(const matm_ramp& r) { return std::isfinite(r.from) && std::isfinite(r.to) && r.from != r.to; }

bool valid(const matm_window& w) { return valid(w.rise) && valid(w.fall); }

// False for NaN, too.
bool within(float v, float low, float high) { return v >= low && v <= high; }

bool positive(float v) { return v > 0.0f && std::isfinite(v); }

int32_t check_sky(const matm_sky_settings& s) {
    if (int32_t r = check_track(&s.ambient, "ambient"); r != MATM_OK) return r;
    if (int32_t r = check_track(&s.zenith, "zenith"); r != MATM_OK) return r;
    if (int32_t r = check_track(&s.horizon, "horizon"); r != MATM_OK) return r;
    if (int32_t r = check_track(&s.exposure, "exposure"); r != MATM_OK) return r;
    if (!finite3(s.moonlit_zenith) || !finite3(s.moonlit_horizon)) return bad("a moonlit colour is not finite");
    if (!std::isfinite(s.moonlit_exposure)) return bad("moonlit_exposure must be finite");
    if (!(s.moon_rise_low < s.moon_rise_high)) return bad("moon_rise_low must be below moon_rise_high");
    if (!valid(s.daylight)) return bad("daylight must be a ramp between two different values");
    if (!valid(s.night_adaptation)) return bad("night_adaptation must be a ramp between two different values");
    if (!std::isfinite(s.night_ambient) || !std::isfinite(s.moon_ambient)) return bad("a night ambient is not finite");
    if (!within(s.night_ambient_deg, -90.0f, 0.0f) || s.night_ambient_deg == 0.0f) {
        return bad("night_ambient_deg must be -90 .. below 0");
    }
    if (!finite3(s.sun_color_low) || !finite3(s.sun_color_golden) || !finite3(s.sun_color_high) || !finite3(s.moon_color)
        || !finite3(s.afterglow)) {
        return bad("a light's colour is not finite");
    }
    if (!(s.sun_golden_y > 0.0f && s.sun_golden_y < s.sun_white_y && s.sun_white_y <= 1.0f)) {
        return bad("sun_golden_y and sun_white_y must be 0 < golden < white <= 1");
    }
    if (!(s.moon_full_y < s.key_switch_y && s.key_switch_y < s.sun_full_y) || !std::isfinite(s.moon_full_y)
        || !std::isfinite(s.sun_full_y)) {
        return bad("moon_full_y, key_switch_y and sun_full_y must increase");
    }
    if (!std::isfinite(s.moon_key)) return bad("moon_key must be finite");
    if (!(s.golden_span_deg > 0.0f && s.golden_span_deg <= 90.0f)) return bad("golden_span_deg must be above 0, up to 90");
    if (!std::isfinite(s.golden_coverage)) return bad("golden_coverage must be finite");
    if (!within(s.evening_cap, 0.0f, 1.0f)) return bad("evening_cap must be 0..1");
    if (!valid(s.afterglow_window)) return bad("afterglow_window must have ramps between different values");
    if (!std::isfinite(s.shadow_rise)) return bad("shadow_rise must be finite");
    if (!within(s.shadow_max_deg, 0.0f, 90.0f)) return bad("shadow_max_deg must be 0..90");
    if (!valid(s.twilight_band)) return bad("twilight_band must have ramps between different values");
    if (!valid(s.painted)) return bad("painted must have ramps between different values");
    if (!positive(s.aerosol_dusk) || !positive(s.aerosol_dawn)) return bad("the aerosols must be > 0");
    if (!positive(s.aerosol_full_x)) return bad("aerosol_full_x must be > 0");
    return MATM_OK;
}

// How far round its daily circle the sun is from the horizon, degrees: positive with it up, negative
// with it down, the same at dawn as at dusk. sin(elevation) = cos(latitude) sin(this) on the
// equinox path, and the pole's horizontal part is that cosine.
float angle_from_horizon(float elevation_deg, const float pole[3]) {
    double cos_lat = std::max(std::hypot(static_cast<double>(pole[0]), static_cast<double>(pole[2])), 1e-6);
    double s = std::sin(static_cast<double>(elevation_deg) * kDegToRad) / cos_lat;
    return static_cast<float>(std::asin(std::clamp(s, -1.0, 1.0)) * kRadToDeg);
}

// A track under the moon: its first key moved toward `moonlit`.
void eval_night_track(const matm_track& track, const float moonlit[3], float moon_light, float elevation, float out[3]) {
    float night[3];
    lerp3(track.keys[0].value, moonlit, moon_light, night);
    eval_track(track, night, elevation, out);
}

// White high up, gold low down, the low hue on the horizon. ONE easing over the whole climb, linear
// through the golden stop: easing each half would hold at gold and then rush to the low hue.
void sun_hue(const matm_sky_settings& s, float y, float out[3]) {
    float hue = smoothstep(0.0f, s.sun_white_y, y);
    float golden = smoothstep(0.0f, s.sun_white_y, s.sun_golden_y);
    if (hue >= golden) {
        lerp3(s.sun_color_golden, s.sun_color_high, (hue - golden) / (1.0f - golden), out);
    } else {
        lerp3(s.sun_color_low, s.sun_color_golden, hue / golden, out);
    }
}

void evening_gold(const matm_sky_settings& s, const matm_celestial_state& c, matm_sky_state& st) {
    float sunset = 0.0f;
    st.sunset_coverage = -kSunsetSoftness;
    float a = angle_from_horizon(c.sun_elevation_deg, c.pole);
    if (std::fabs(a) < s.golden_span_deg) {
        sunset = a > 0.0f ? 1.0f - a / s.golden_span_deg : 1.0f;
        float retreat = std::max(0.0f, -a / s.golden_span_deg);
        st.sunset_coverage = lerp(s.golden_coverage, -kSunsetSoftness, retreat);
    }
    scale3(kSunsetGoldLow, sunset, st.sunset_color);
    // Overhead is half-way round from the sun, but the gold hugs the horizon, so the sky's colour
    // over the fog and the clouds keeps only a hint of it. The horizon averages its ring.
    st.evening = std::min(sunset * sunset_around(st.sunset_coverage, 0.5f), s.evening_cap);
    lerp3(st.clear_zenith, kSunsetGoldHigh, st.evening, st.zenith);
    lerp3(st.clear_horizon, kSunsetGoldLow, sunset * clamp01(st.sunset_coverage), st.horizon);
    float middle[3];
    lerp3(st.zenith, st.horizon, 0.5f, middle);
    lerp3(middle, st.zenith, st.evening, st.sky_color);
    lerp3(st.clear_zenith, st.clear_horizon, 0.5f, st.clear_sky_color);
}

void key_light(const matm_sky_settings& s, const matm_celestial_state& c, matm_sky_state& st) {
    float sun_y = c.sun_direction[1];
    st.key_is_moon = sun_y <= s.key_switch_y ? 1 : 0;
    if (st.key_is_moon != 0) {
        copy3(c.moon_direction, st.key_direction);
        // From nothing at the hand-over, so shadows never jump.
        scale3(s.moon_color, s.moon_key * st.moon_light * smoothstep(s.key_switch_y, s.moon_full_y, sun_y), st.key_light);
    } else {
        copy3(c.sun_direction, st.key_direction);
        copy3(st.sun_light, st.key_light);
    }
}

void grey(const matm_sky_veil& v, float color[3]) {
    float lum = v.luminance[0] * color[0] + v.luminance[1] * color[1] + v.luminance[2] * color[2];
    for (int i = 0; i < 3; i++) color[i] = lerp(color[i], v.grey[i] * lum, v.greying);
}

}  // namespace

}  // namespace mason::atmosphere

using namespace mason::atmosphere;

extern "C" {

int32_t matm_sky_at(const matm_sky_settings* settings, const matm_celestial_state* celestial, matm_sky_state* out) {
    clear_error();
    if (settings == nullptr || celestial == nullptr || out == nullptr) return bad("null argument");
    const matm_sky_settings& s = *settings;
    const matm_celestial_state& c = *celestial;
    if (int32_t r = check_sky(s); r != MATM_OK) return r;
    float elevation = c.sun_elevation_deg;
    if (std::isnan(elevation)) return bad("the sun's elevation is not a number");
    if (!finite3(c.sun_direction) || !finite3(c.moon_direction)) return bad("a direction is not finite");
    if (!finite3(c.pole) || (c.pole[0] == 0.0f && c.pole[1] == 0.0f && c.pole[2] == 0.0f)) {
        return bad("the celestial state has no pole");
    }
    float sun_y = c.sun_direction[1];
    float v[3];
    matm_sky_state st{};
    copy3(c.sun_direction, st.sun_direction);
    copy3(c.moon_direction, st.moon_direction);
    st.moon_phase = c.moon_phase;
    // The moon lights the sky only while it is up, and fully only once clear of the horizon.
    st.moon_light = c.moon_brightness * smoothstep(s.moon_rise_low, s.moon_rise_high, c.moon_direction[1]);

    eval_night_track(s.zenith, s.moonlit_zenith, st.moon_light, elevation, st.clear_zenith);
    eval_night_track(s.horizon, s.moonlit_horizon, st.moon_light, elevation, st.clear_horizon);
    evening_gold(s, c, st);

    // Haze: the day lifts dust into the air and the night lets it settle, so dusk is not dawn.
    float side = smoothstep(0.0f, s.aerosol_full_x, std::fabs(c.sun_direction[0]));
    st.aerosol = 1.0f + (c.sun_direction[0] > 0.0f ? s.aerosol_dusk - 1.0f : s.aerosol_dawn - 1.0f) * side;
    scale3(s.afterglow, at(s.afterglow_window, elevation) * st.aerosol, st.sun_glow);

    sun_hue(s, sun_y, st.sun_color);
    scale3(st.sun_color, smoothstep(s.key_switch_y, s.sun_full_y, sun_y), st.sun_light);
    key_light(s, c, st);
    for (int i = 0; i < 3; i++) st.aureole[i] = kAureoleTint[i] * st.sun_color[i] * kAureoleStrength;
    st.aureole_width = kAureoleWidth * st.aerosol;

    // The Earth's shadow is the colour the gold leaves behind.
    copy3(st.clear_horizon, st.earth_shadow);
    float edge = std::max(std::min(-elevation * s.shadow_rise, s.shadow_max_deg), 0.0f);
    st.earth_shadow_height = static_cast<float>(std::sin(static_cast<double>(edge) * kDegToRad));
    st.twilight_band = at(s.twilight_band, elevation);

    st.daylight = at(s.daylight, elevation);
    st.night_adaptation = at(s.night_adaptation, elevation);
    st.painted = at(s.painted, elevation);
    eval_track(s.ambient, nullptr, elevation, v);
    st.day_ambient = v[0];
    float night = s.night_ambient + s.moon_ambient * st.moon_light;
    if (elevation >= 0.0f) {
        st.ambient = std::max(st.day_ambient, night);
    } else {
        eval_track(s.ambient, nullptr, 0.0f, v);
        st.ambient = lerp(night, v[0], smoothstep(s.night_ambient_deg, 0.0f, elevation));
    }
    const float moonlit[3] = {s.moonlit_exposure, 0.0f, 0.0f};
    eval_night_track(s.exposure, moonlit, st.moon_light, elevation, v);
    st.exposure = static_cast<float>(std::exp2(static_cast<double>(v[0])));
    *out = st;
    return MATM_OK;
}

int32_t matm_sky_veiled(const matm_sky_state* sky, const matm_sky_veil* veil, matm_sky_state* out) {
    clear_error();
    if (sky == nullptr || veil == nullptr || out == nullptr) return bad("null argument");
    const matm_sky_veil& v = *veil;
    if (!within(v.overcast, 0.0f, 1.0f)) return bad("overcast must be 0..1");
    if (!within(v.greying, 0.0f, 1.0f)) return bad("greying must be 0..1");
    if (!finite3(v.grey) || !finite3(v.luminance)) return bad("the overcast's grey is not finite");
    if (!within(v.aureole, 0.0f, 1.0f)) return bad("aureole must be 0..1");
    if (!within(v.sea_horizon, -1.0f, 0.0f)) return bad("sea_horizon must be -1..0");
    matm_sky_state st = *sky;
    grey(v, st.zenith);
    grey(v, st.horizon);
    grey(v, st.clear_zenith);
    grey(v, st.clear_horizon);
    grey(v, st.sky_color);
    grey(v, st.clear_sky_color);
    grey(v, st.sunset_color);
    grey(v, st.earth_shadow);
    float clear = 1.0f - v.overcast;
    scale3(st.sun_glow, clear, st.sun_glow);
    st.twilight_band *= clear;
    // Whole until the sun reaches the sea's edge, gone kSunSink below it (sky.frag paintedSun).
    float lit = smoothstep(v.sea_horizon - kSunSink, v.sea_horizon, st.sun_direction[1]);
    scale3(st.aureole, lit * clear * v.aureole, st.aureole);
    st.sea_horizon = v.sea_horizon;
    *out = st;
    return MATM_OK;
}

float matm_sea_horizon(float eye_above_sea, float reach) {
    double above = static_cast<double>(std::max(eye_above_sea, 0.0f));
    // 0 - x rather than -x: level is 0, not -0.
    return static_cast<float>(0.0 - std::sin(std::atan2(above, static_cast<double>(reach))));
}

float matm_sunset_weight(float coverage, const float dir[3], const float sun_direction[3]) {
    if (dir == nullptr || sun_direction == nullptr) return std::nanf("");
    float sun_flat = std::hypot(sun_direction[0], sun_direction[2]);
    float sx = sun_flat > 1e-4f ? sun_direction[0] / sun_flat : 0.0f;
    float sz = sun_flat > 1e-4f ? sun_direction[2] / sun_flat : 0.0f;
    float along = dir[0] * sx + dir[2] * sz;
    float dir_flat = std::hypot(dir[0], dir[2]);
    float toward = dir_flat > 1e-4f ? along / dir_flat : 0.0f;
    float height = lerp(kSunsetHeightAway, kSunsetHeightSun, 0.5f + 0.5f * toward);
    return sunset_around(coverage, 0.5f - 0.5f * along) * std::exp(-std::max(dir[1], 0.0f) / height);
}

}  // extern "C"
