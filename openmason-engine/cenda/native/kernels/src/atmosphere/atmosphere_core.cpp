// Mason atmosphere (matm_*): the celestial cycle, the clock and the curves. No GL.
//
// The sun, the moon and the clock are ports of Stonebreak's TimeOfDay and MoonCycle (OpenMason
// #125), kept operation for operation and in the same float / double widths so a game that moves
// onto them sees the sky it had: its parity tests compare against frozen copies of the Java.
// One deliberate difference: the moon's rotation about the pole takes its half-angle cosine from
// cos(), where the Java (JOML's float rotateAxis) took sqrt(1 - sin^2) and lost up to 2.6e-4 of a
// unit vector near a half turn (the full moon). This one is exact to float precision.

#include "atmosphere_internal.hpp"

#include <atomic>
#include <cmath>
#include <cstring>
#include <limits>

// The Java binding marshals these by offset (com.openmason.engine.atmosphere): a layout change is an ABI change.
static_assert(sizeof(matm_celestial_settings) == 48);
static_assert(sizeof(matm_celestial_state) == 80);
static_assert(sizeof(matm_clock) == 24);
static_assert(sizeof(matm_track_key) == 20);
static_assert(sizeof(matm_track) == 244);
static_assert(sizeof(matm_sky_settings) == 764);
static_assert(sizeof(matm_sky_state) == 32);
static_assert(sizeof(matm_fog_layer) == 20);
static_assert(sizeof(matm_fog_settings) == 56);
static_assert(sizeof(matm_fog_frame) == 144);

namespace mason::atmosphere {

namespace {

thread_local std::string t_error;

constexpr double kPi = 3.14159265358979323846;
constexpr double kDegToRad = 0.017453292519943295;  // java.lang.Math.toRadians' factor
constexpr double kRadToDeg = 57.29577951308232;     // java.lang.Math.toDegrees' factor

int64_t floor_mod(int64_t a, int64_t b) {
    int64_t m = a % b;
    return m < 0 ? m + b : m;
}

int64_t floor_div(int64_t a, int64_t b) {
    int64_t q = a / b;
    return (a % b != 0 && ((a < 0) != (b < 0))) ? q - 1 : q;
}

float clamp01(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }

float smoothstep(float e0, float e1, float x) {
    float t = clamp01((x - e0) / (e1 - e0));
    return t * t * (3.0f - 2.0f * t);
}

bool finite3(const float v[3]) { return std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]); }

struct Latitude {
    float sin_lat;
    float cos_lat;
    float sin_decl;
    float cos_decl;
};

Latitude latitude_of(const matm_celestial_settings& s) {
    double lat = static_cast<double>(s.latitude_deg) * kDegToRad;
    double decl = static_cast<double>(s.declination_deg) * kDegToRad;
    return {static_cast<float>(std::sin(lat)), static_cast<float>(std::cos(lat)),
            static_cast<float>(std::sin(decl)), static_cast<float>(std::cos(decl))};
}

float sky_angle(const matm_celestial_settings& s, float day_progress) {
    double p = static_cast<double>(day_progress) - std::floor(static_cast<double>(day_progress));
    p -= static_cast<double>(s.twilight_dilation) * std::sin(4.0 * kPi * p) / (4.0 * kPi);
    return static_cast<float>(2.0 * kPi * (p - 0.25));
}

void direction_at(const matm_celestial_settings& s, const Latitude& lat, float day_progress, float out[3]) {
    float h = sky_angle(s, day_progress);
    float cos_h = static_cast<float>(std::cos(static_cast<double>(h)));
    float x = static_cast<float>(std::sin(static_cast<double>(h)));
    float y = lat.cos_lat * cos_h;
    float z = lat.sin_lat * cos_h;
    if (s.declination_deg != 0.0f) {
        // Off the equinox the body rides a small circle round the pole (0, sin, -cos).
        x = lat.cos_decl * x;
        y = lat.cos_decl * y + lat.sin_decl * lat.sin_lat;
        z = lat.cos_decl * z - lat.sin_decl * lat.cos_lat;
    }
    out[0] = x;
    out[1] = y;
    out[2] = z;
}

// v turned by `angle` about the unit axis `a` (right-handed), through the half-angle quaternion.
void rotate_axis(const float v[3], float angle, const float a[3], float out[3]) {
    float half = angle * 0.5f;
    float s = static_cast<float>(std::sin(static_cast<double>(half)));
    float qw = static_cast<float>(std::cos(static_cast<double>(half)));
    float qx = a[0] * s, qy = a[1] * s, qz = a[2] * s;
    float w2 = qw * qw, x2 = qx * qx, y2 = qy * qy, z2 = qz * qz, zw = qz * qw;
    float xy = qx * qy, xz = qx * qz, yw = qy * qw, yz = qy * qz, xw = qx * qw;
    float x = v[0], y = v[1], z = v[2];
    out[0] = (w2 + x2 - z2 - y2) * x + (-zw + xy - zw + xy) * y + (yw + xz + xz + yw) * z;
    out[1] = (xy + zw + zw + xy) * x + (y2 - z2 + w2 - x2) * y + (yz + yz - xw - xw) * z;
    out[2] = (xz - yw + xz - yw) * x + (yz + yz + xw + xw) * y + (z2 - y2 - x2 + w2) * z;
}

float moon_phase(const matm_celestial_settings& s, int64_t day, int64_t tick) {
    double tpd = static_cast<double>(s.ticks_per_day);
    double days = std::fmod(static_cast<double>(day), s.moon_cycle_days);
    if (days < 0.0) days += s.moon_cycle_days;
    days += (static_cast<double>(tick) - s.moon_epoch_days * tpd) / tpd;
    double p = days / s.moon_cycle_days;
    return static_cast<float>(p - std::floor(p));
}

float moon_elongation(float phase) { return static_cast<float>(2.0 * kPi * static_cast<double>(phase)); }

float moon_illuminated(float phase) {
    return static_cast<float>(1.0 - std::cos(static_cast<double>(moon_elongation(phase)))) * 0.5f;
}

float moon_brightness(float phase) {
    double e = static_cast<double>(moon_elongation(phase)) * kRadToDeg;
    double alpha = std::fabs(180.0 - e);  // the phase angle: 0 at full, 180 at new
    double magnitude = 0.026 * alpha + 4e-9 * std::pow(alpha, 4.0);
    return static_cast<float>(std::pow(10.0, -0.4 * magnitude));
}

int64_t max_total(const matm_celestial_settings& s) {
    return (s.max_day + 1) * static_cast<int64_t>(s.ticks_per_day) - 1;
}

bool valid_total(const matm_celestial_settings& s, int64_t ticks) { return ticks >= 0 && ticks <= max_total(s); }

std::atomic_ref<int64_t> total_of(matm_clock* clock) { return std::atomic_ref<int64_t>(clock->total_ticks); }

int32_t range_error(const matm_celestial_settings& s, int64_t ticks) {
    set_error("world time must be 0.." + std::to_string(max_total(s)) + " ticks, got " + std::to_string(ticks));
    return MATM_ERR_RANGE;
}

void snap(matm_clock* clock, int64_t ticks) {
    total_of(clock).store(ticks);
    clock->sub_tick = 0.0f;
}

int32_t check_track(const matm_track* track, const char* name) {
    if (track == nullptr) return bad(std::string("null track: ") + name);
    if (track->key_count < 1 || track->key_count > MATM_TRACK_MAX_KEYS) {
        return bad(std::string(name) + ": key_count must be 1.." + std::to_string(MATM_TRACK_MAX_KEYS));
    }
    for (int i = 0; i < track->key_count; i++) {
        const matm_track_key& k = track->keys[i];
        if (!std::isfinite(k.x) || !finite3(k.value)) return bad(std::string(name) + ": a key is not finite");
        if (i > 0 && !(k.x > track->keys[i - 1].x)) return bad(std::string(name) + ": keys must increase in x");
        if (i > 0 && (k.ease < MATM_EASE_LINEAR || k.ease > MATM_EASE_LINEAR_SINE)) {
            return bad(std::string(name) + ": unknown ease");
        }
    }
    return MATM_OK;
}

// `first` (when given) stands in for the first key's value: the moonlit night.
void eval_track(const matm_track& track, const float* first, float x, float out[3]) {
    const float* v0 = first != nullptr ? first : track.keys[0].value;
    int hi = 1;
    while (hi < track.key_count && x > track.keys[hi].x) hi++;
    if (hi >= track.key_count) {
        const float* last = track.key_count == 1 ? v0 : track.keys[track.key_count - 1].value;
        std::memcpy(out, last, 3 * sizeof(float));
        return;
    }
    const matm_track_key& a = track.keys[hi - 1];
    const matm_track_key& b = track.keys[hi];
    const float* va = hi == 1 ? v0 : a.value;
    float t;
    switch (b.ease) {
        case MATM_EASE_SMOOTH:
            t = smoothstep(a.x, b.x, x);
            break;
        case MATM_EASE_LINEAR_SINE: {
            double sa = std::sin(static_cast<double>(a.x) * kDegToRad);
            double sb = std::sin(static_cast<double>(b.x) * kDegToRad);
            double sx = std::sin(static_cast<double>(x) * kDegToRad);
            t = clamp01(static_cast<float>((sx - sa) / (sb - sa)));
            break;
        }
        default:
            t = clamp01((x - a.x) / (b.x - a.x));
            break;
    }
    for (int i = 0; i < 3; i++) out[i] = va[i] + (b.value[i] - va[i]) * t;
}

}  // namespace

void set_error(const std::string& text) { t_error = text; }

void clear_error() { t_error.clear(); }

int32_t bad(const std::string& text) {
    set_error(text);
    return MATM_ERR_ARG;
}

int32_t check_celestial(const matm_celestial_settings* s) {
    if (s == nullptr) return bad("null celestial settings");
    if (s->ticks_per_day <= 0) return bad("ticks_per_day must be > 0");
    if (s->max_day < 0 || s->max_day > (std::numeric_limits<int64_t>::max() / s->ticks_per_day) - 2) {
        return bad("max_day out of range");
    }
    if (!(s->day_length_seconds > 0.0f) || !std::isfinite(s->day_length_seconds)) {
        return bad("day_length_seconds must be > 0");
    }
    if (!(s->latitude_deg > -90.0f && s->latitude_deg < 90.0f)) return bad("latitude_deg must be inside (-90, 90)");
    if (!(s->declination_deg >= -90.0f && s->declination_deg <= 90.0f)) return bad("declination_deg must be -90..90");
    if (!(s->twilight_dilation >= 0.0f && s->twilight_dilation < 1.0f)) return bad("twilight_dilation must be 0..<1");
    if (!(s->max_speed > 0.0f) || !std::isfinite(s->max_speed)) return bad("max_speed must be > 0");
    if (!(s->moon_cycle_days > 0.0) || !std::isfinite(s->moon_cycle_days)) return bad("moon_cycle_days must be > 0");
    if (!std::isfinite(s->moon_epoch_days)) return bad("moon_epoch_days must be finite");
    return MATM_OK;
}

}  // namespace mason::atmosphere

using namespace mason::atmosphere;

extern "C" {

int32_t matm_abi_version(void) { return MATM_ABI_VERSION; }

const char* matm_last_error(void) { return t_error.c_str(); }

int32_t matm_celestial_settings_default(matm_celestial_settings* out) {
    clear_error();
    if (out == nullptr) return bad("null out");
    *out = matm_celestial_settings{};
    out->max_day = 1'000'000'000LL;
    out->ticks_per_day = 24000;
    out->day_length_seconds = 1440.0f;
    out->latitude_deg = 45.0f;
    out->declination_deg = 0.0f;
    out->twilight_dilation = 0.0f;
    out->max_speed = 1000.0f;
    out->moon_cycle_days = 29.530588;
    out->moon_epoch_days = 0.0;
    return MATM_OK;
}

int32_t matm_celestial_settings_check(const matm_celestial_settings* settings) {
    clear_error();
    return check_celestial(settings);
}

int32_t matm_celestial_at(const matm_celestial_settings* settings, int64_t total_ticks, matm_celestial_state* out) {
    clear_error();
    if (int32_t r = check_celestial(settings); r != MATM_OK) return r;
    if (out == nullptr) return bad("null out");
    if (total_ticks < 0) return bad("total_ticks must be >= 0");
    const matm_celestial_settings& s = *settings;
    matm_celestial_state st{};
    st.day = total_ticks / s.ticks_per_day;
    st.tick = total_ticks % s.ticks_per_day;
    st.day_progress = static_cast<float>(st.tick) / static_cast<float>(s.ticks_per_day);
    st.sky_angle = sky_angle(s, st.day_progress);
    Latitude lat = latitude_of(s);
    direction_at(s, lat, st.day_progress, st.sun_direction);
    st.pole[0] = 0.0f;
    st.pole[1] = lat.sin_lat;
    st.pole[2] = -lat.cos_lat;
    float y = st.sun_direction[1] < -1.0f ? -1.0f : (st.sun_direction[1] > 1.0f ? 1.0f : st.sun_direction[1]);
    st.sun_elevation_deg = static_cast<float>(std::asin(static_cast<double>(y)) * kRadToDeg);
    st.moon_phase = moon_phase(s, st.day, st.tick);
    st.moon_elongation = moon_elongation(st.moon_phase);
    st.moon_illuminated = moon_illuminated(st.moon_phase);
    st.moon_brightness = moon_brightness(st.moon_phase);
    // A positive turn about the pole carries the sun forward; the moon is turned back.
    rotate_axis(st.sun_direction, -st.moon_elongation, st.pole, st.moon_direction);
    *out = st;
    return MATM_OK;
}

float matm_celestial_sky_angle(const matm_celestial_settings* settings, float day_progress) {
    clear_error();
    if (check_celestial(settings) != MATM_OK) return std::numeric_limits<float>::quiet_NaN();
    return sky_angle(*settings, day_progress);
}

int32_t matm_celestial_direction(const matm_celestial_settings* settings, float day_progress, float out[3]) {
    clear_error();
    if (int32_t r = check_celestial(settings); r != MATM_OK) return r;
    if (out == nullptr) return bad("null out");
    direction_at(*settings, latitude_of(*settings), day_progress, out);
    return MATM_OK;
}

int32_t matm_celestial_pole(const matm_celestial_settings* settings, float out[3]) {
    clear_error();
    if (int32_t r = check_celestial(settings); r != MATM_OK) return r;
    if (out == nullptr) return bad("null out");
    Latitude lat = latitude_of(*settings);
    out[0] = 0.0f;
    out[1] = lat.sin_lat;
    out[2] = -lat.cos_lat;
    return MATM_OK;
}

float matm_moon_phase(const matm_celestial_settings* settings, int64_t day, int64_t tick) {
    clear_error();
    if (check_celestial(settings) != MATM_OK) return std::numeric_limits<float>::quiet_NaN();
    return moon_phase(*settings, day, tick);
}

float matm_moon_elongation(float phase) { return moon_elongation(phase); }

float matm_moon_illuminated(float phase) { return moon_illuminated(phase); }

float matm_moon_brightness(float phase) { return moon_brightness(phase); }

int64_t matm_clock_max_total(const matm_celestial_settings* settings) {
    clear_error();
    if (check_celestial(settings) != MATM_OK) return 0;
    return max_total(*settings);
}

int32_t matm_clock_init(matm_clock* clock, const matm_celestial_settings* settings, int64_t total_ticks) {
    clear_error();
    if (clock == nullptr) return bad("null clock");
    if (int32_t r = check_celestial(settings); r != MATM_OK) return r;
    if (!valid_total(*settings, total_ticks)) return range_error(*settings, total_ticks);
    clock->speed = 1.0f;
    clock->frozen = 0;
    clock->reserved = 0;
    snap(clock, total_ticks);
    return MATM_OK;
}

int64_t matm_clock_total(const matm_clock* clock) {
    if (clock == nullptr) return 0;
    return total_of(const_cast<matm_clock*>(clock)).load();
}

int32_t matm_clock_advance(matm_clock* clock, const matm_celestial_settings* settings, float delta_seconds) {
    clear_error();
    if (clock == nullptr) return bad("null clock");
    if (int32_t r = check_celestial(settings); r != MATM_OK) return r;
    if (!std::isfinite(delta_seconds) || delta_seconds < 0.0f) {
        return bad("deltaTime must be finite and >= 0, got " + std::to_string(delta_seconds));
    }
    if (clock->frozen != 0) return MATM_OK;
    float ticks_per_second = (static_cast<float>(settings->ticks_per_day) / settings->day_length_seconds) * clock->speed;
    float ticks_to_add = ticks_per_second * delta_seconds + clock->sub_tick;
    if (!(ticks_to_add < 9.0e18f)) return range_error(*settings, std::numeric_limits<int64_t>::max());
    int64_t whole = static_cast<int64_t>(ticks_to_add);
    if (whole != 0) {
        int64_t now = total_of(clock).load();
        if (whole > max_total(*settings) - now) return range_error(*settings, max_total(*settings));
        total_of(clock).store(now + whole);
    }
    clock->sub_tick = ticks_to_add - static_cast<float>(whole);
    return MATM_OK;
}

int32_t matm_clock_set(matm_clock* clock, const matm_celestial_settings* settings, int64_t total_ticks) {
    clear_error();
    if (clock == nullptr) return bad("null clock");
    if (int32_t r = check_celestial(settings); r != MATM_OK) return r;
    if (!valid_total(*settings, total_ticks)) return range_error(*settings, total_ticks);
    snap(clock, total_ticks);
    return MATM_OK;
}

int32_t matm_clock_set_time_of_day(matm_clock* clock, const matm_celestial_settings* settings, int64_t tick) {
    clear_error();
    if (clock == nullptr) return bad("null clock");
    if (int32_t r = check_celestial(settings); r != MATM_OK) return r;
    int64_t tpd = settings->ticks_per_day;
    int64_t day = total_of(clock).load() / tpd;
    snap(clock, day * tpd + floor_mod(tick, tpd));
    return MATM_OK;
}

int32_t matm_clock_set_speed(matm_clock* clock, const matm_celestial_settings* settings, float speed) {
    clear_error();
    if (clock == nullptr) return bad("null clock");
    if (int32_t r = check_celestial(settings); r != MATM_OK) return r;
    if (!(speed >= 0.0f && speed <= settings->max_speed)) {  // false for NaN
        return bad("timeSpeed must be 0.." + std::to_string(settings->max_speed) + ", got " + std::to_string(speed));
    }
    clock->speed = speed;
    return MATM_OK;
}

int32_t matm_clock_nudge(matm_clock* clock, const matm_celestial_settings* settings, int64_t authority_ticks,
                         int64_t snap_ticks, float converge_fraction) {
    clear_error();
    if (clock == nullptr) return bad("null clock");
    if (int32_t r = check_celestial(settings); r != MATM_OK) return r;
    if (snap_ticks < 0) return bad("snap_ticks must be >= 0");
    if (!(converge_fraction > 0.0f && converge_fraction <= 1.0f)) return bad("converge_fraction must be in (0, 1]");
    if (!valid_total(*settings, authority_ticks)) return range_error(*settings, authority_ticks);
    int64_t tpd = settings->ticks_per_day;
    int64_t target = floor_mod(authority_ticks, tpd);
    int64_t tick = total_of(clock).load() % tpd;
    int64_t delta = target - tick;
    // The shorter way round the day, so 23900 -> 100 converges forward across midnight.
    if (delta > tpd / 2) {
        delta -= tpd;
    } else if (delta < -tpd / 2) {
        delta += tpd;
    }
    if ((delta < 0 ? -delta : delta) > snap_ticks) {
        snap(clock, authority_ticks);
        return MATM_OK;
    }
    if (delta != 0) {
        // Round half up, as java.lang.Math.round.
        int64_t step = static_cast<int64_t>(
            std::floor(static_cast<double>(static_cast<float>(delta) * converge_fraction) + 0.5));
        if (step == 0) step = delta > 0 ? 1 : -1;  // always make progress on a tiny error
        tick = floor_mod(tick + step, tpd);
    }
    int64_t day = floor_div(authority_ticks - tick + tpd / 2, tpd);
    if (day < 0) {
        // Behind an authority still on its first ticks: there is no day before day 0.
        snap(clock, authority_ticks);
        return MATM_OK;
    }
    int64_t next = day * tpd + tick;
    if (!valid_total(*settings, next)) return range_error(*settings, next);
    total_of(clock).store(next);
    return MATM_OK;
}

int32_t matm_track_eval(const matm_track* track, float x, float out[3]) {
    clear_error();
    if (int32_t r = check_track(track, "track"); r != MATM_OK) return r;
    if (out == nullptr) return bad("null out");
    if (std::isnan(x)) return bad("x is not a number");
    eval_track(*track, nullptr, x, out);
    return MATM_OK;
}

int32_t matm_sky_at(const matm_sky_settings* settings, const matm_celestial_state* celestial, matm_sky_state* out) {
    clear_error();
    if (settings == nullptr || celestial == nullptr || out == nullptr) return bad("null argument");
    if (int32_t r = check_track(&settings->ambient, "ambient"); r != MATM_OK) return r;
    if (int32_t r = check_track(&settings->zenith, "zenith"); r != MATM_OK) return r;
    if (int32_t r = check_track(&settings->horizon, "horizon"); r != MATM_OK) return r;
    if (!finite3(settings->moonlit_zenith) || !finite3(settings->moonlit_horizon)) return bad("a moonlit colour is not finite");
    if (!(settings->moon_rise_low < settings->moon_rise_high)) return bad("moon_rise_low must be below moon_rise_high");
    float elevation = celestial->sun_elevation_deg;
    if (std::isnan(elevation)) return bad("the sun's elevation is not a number");
    matm_sky_state st{};
    // The moon lights the sky only while it is up, and fully only once clear of the horizon.
    st.moon_light = celestial->moon_brightness
                    * smoothstep(settings->moon_rise_low, settings->moon_rise_high, celestial->moon_direction[1]);
    float ambient[3];
    eval_track(settings->ambient, nullptr, elevation, ambient);
    st.ambient = ambient[0];
    float night[3];
    const float* dark = settings->zenith.keys[0].value;
    for (int i = 0; i < 3; i++) night[i] = dark[i] + (settings->moonlit_zenith[i] - dark[i]) * st.moon_light;
    eval_track(settings->zenith, night, elevation, st.zenith);
    dark = settings->horizon.keys[0].value;
    for (int i = 0; i < 3; i++) night[i] = dark[i] + (settings->moonlit_horizon[i] - dark[i]) * st.moon_light;
    eval_track(settings->horizon, night, elevation, st.horizon);
    *out = st;
    return MATM_OK;
}

}  // extern "C"
