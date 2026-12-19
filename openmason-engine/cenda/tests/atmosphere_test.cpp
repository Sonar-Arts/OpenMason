// Mason atmosphere (matm_*, OpenMason #125): the celestial cycle, the clock, the curves and the
// fog model's closed form, all without a GL context. The fog's shader is checked against
// matm_fog_eval by the engine's opt-in GL test (FogBlockGlTest, -Dopenmason.atmosphere.gl=true).
// Plain CHECKs.

#include "mason/atmosphere.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <limits>
#include <sstream>
#include <string>

namespace {

int failures = 0;

#define CHECK(cond)                                                                       \
    do {                                                                                  \
        if (!(cond)) {                                                                    \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                                   \
        }                                                                                 \
    } while (0)

#define CHECK_NEAR(a, b, eps)                                                                              \
    do {                                                                                                   \
        double va = static_cast<double>(a), vb = static_cast<double>(b);                                   \
        if (!(std::fabs(va - vb) <= (eps))) {                                                              \
            std::fprintf(stderr, "%s:%d: CHECK_NEAR failed: %s = %.9g, %s = %.9g\n", __FILE__, __LINE__, #a, \
                         va, #b, vb);                                                                      \
            ++failures;                                                                                    \
        }                                                                                                  \
    } while (0)

const double kPi = 3.14159265358979323846;

bool error_mentions(const char* text) { return std::strstr(matm_last_error(), text) != nullptr; }

double length3(const float v[3]) { return std::sqrt(double(v[0]) * v[0] + double(v[1]) * v[1] + double(v[2]) * v[2]); }

double dot3(const float a[3], const float b[3]) { return double(a[0]) * b[0] + double(a[1]) * b[1] + double(a[2]) * b[2]; }

matm_celestial_settings world() {
    matm_celestial_settings s{};
    CHECK(matm_celestial_settings_default(&s) == MATM_OK);
    s.latitude_deg = 40.0f;
    s.twilight_dilation = 0.4f;
    s.day_length_seconds = 2400.0f;
    s.moon_cycle_days = 8.0;
    s.moon_epoch_days = 0.75;
    return s;
}

void test_handshake_and_defaults() {
    CHECK(matm_abi_version() == MATM_ABI_VERSION);
    matm_celestial_settings s{};
    CHECK(matm_celestial_settings_default(&s) == MATM_OK);
    CHECK(s.ticks_per_day == 24000);
    CHECK(s.moon_cycle_days > 29.5 && s.moon_cycle_days < 29.6);
    CHECK(matm_celestial_settings_check(&s) == MATM_OK);
    CHECK(matm_celestial_settings_default(nullptr) == MATM_ERR_ARG);
    CHECK(matm_celestial_settings_check(nullptr) == MATM_ERR_ARG);
    matm_celestial_settings bad = s;
    bad.ticks_per_day = 0;
    CHECK(matm_celestial_settings_check(&bad) == MATM_ERR_ARG);
    CHECK(error_mentions("ticks_per_day"));
    bad = s;
    bad.latitude_deg = 90.0f;
    CHECK(matm_celestial_settings_check(&bad) == MATM_ERR_ARG);
    bad = s;
    bad.twilight_dilation = 1.0f;
    CHECK(matm_celestial_settings_check(&bad) == MATM_ERR_ARG);
    bad = s;
    bad.moon_cycle_days = 0.0;
    CHECK(matm_celestial_settings_check(&bad) == MATM_ERR_ARG);
    bad = s;
    bad.day_length_seconds = std::numeric_limits<float>::quiet_NaN();
    CHECK(matm_celestial_settings_check(&bad) == MATM_ERR_ARG);
}

void test_sun_path() {
    matm_celestial_settings s = world();
    matm_celestial_state st{};
    // Sunrise: due east (-X), on the horizon.
    CHECK(matm_celestial_at(&s, 0, &st) == MATM_OK);
    CHECK_NEAR(st.sun_direction[0], -1.0, 1e-6);
    CHECK_NEAR(st.sun_direction[1], 0.0, 1e-6);
    CHECK_NEAR(st.sun_elevation_deg, 0.0, 1e-4);
    CHECK_NEAR(st.sky_angle, -kPi / 2, 1e-6);
    // Noon: 90 - latitude up, toward the south (+Z).
    CHECK(matm_celestial_at(&s, 6000, &st) == MATM_OK);
    CHECK_NEAR(st.sun_elevation_deg, 50.0, 1e-3);
    CHECK(st.sun_direction[2] > 0.0f);
    CHECK_NEAR(st.sun_direction[0], 0.0, 1e-6);
    CHECK_NEAR(st.sky_angle, 0.0, 1e-6);
    // Sunset: due west (+X).
    CHECK(matm_celestial_at(&s, 12000, &st) == MATM_OK);
    CHECK_NEAR(st.sun_direction[0], 1.0, 1e-6);
    CHECK_NEAR(st.sun_elevation_deg, 0.0, 1e-4);
    // Midnight: as far below the north horizon as noon was above the south one.
    CHECK(matm_celestial_at(&s, 18000, &st) == MATM_OK);
    CHECK_NEAR(st.sun_elevation_deg, -50.0, 1e-3);
    CHECK(st.sun_direction[2] < 0.0f);
    // The pole stands latitude up in the north, and the sun stays 90 degrees from it all day.
    CHECK_NEAR(st.pole[1], std::sin(40.0 * kPi / 180.0), 1e-6);
    CHECK_NEAR(st.pole[2], -std::cos(40.0 * kPi / 180.0), 1e-6);
    for (int64_t t = 0; t < 24000; t += 250) {
        CHECK(matm_celestial_at(&s, 5 * 24000 + t, &st) == MATM_OK);
        CHECK(st.day == 5 && st.tick == t);
        CHECK_NEAR(length3(st.sun_direction), 1.0, 1e-5);
        CHECK_NEAR(length3(st.moon_direction), 1.0, 1e-5);
        CHECK_NEAR(dot3(st.sun_direction, st.pole), 0.0, 1e-5);
    }
    // The dilation slows the sky at the horizon: one tick after sunrise the sun has climbed 0.6 of
    // what an undilated sky gives.
    matm_celestial_settings plain = s;
    plain.twilight_dilation = 0.0f;
    matm_celestial_state slow{}, fast{};
    CHECK(matm_celestial_at(&s, 100, &slow) == MATM_OK);
    CHECK(matm_celestial_at(&plain, 100, &fast) == MATM_OK);
    CHECK_NEAR(slow.sun_elevation_deg / fast.sun_elevation_deg, 0.6, 5e-3);
    // The pure functions agree with the state.
    float dir[3];
    CHECK(matm_celestial_direction(&s, 0.25f, dir) == MATM_OK);
    CHECK(matm_celestial_at(&s, 6000, &st) == MATM_OK);
    CHECK(dir[0] == st.sun_direction[0] && dir[1] == st.sun_direction[1] && dir[2] == st.sun_direction[2]);
    CHECK(matm_celestial_sky_angle(&s, 0.25f) == st.sky_angle);
    CHECK(matm_celestial_sky_angle(&s, 1.25f) == st.sky_angle);  // only the fraction counts
    float pole[3];
    CHECK(matm_celestial_pole(&s, pole) == MATM_OK);
    CHECK(pole[1] == st.pole[1] && pole[2] == st.pole[2]);
    CHECK(matm_celestial_at(&s, -1, &st) == MATM_ERR_ARG);
    CHECK(matm_celestial_at(&s, 0, nullptr) == MATM_ERR_ARG);
    CHECK(std::isnan(matm_celestial_sky_angle(nullptr, 0.0f)));
}

void test_seasons() {
    matm_celestial_settings s = world();
    s.declination_deg = 23.44f;  // midsummer
    matm_celestial_state st{};
    CHECK(matm_celestial_at(&s, 6000, &st) == MATM_OK);
    CHECK_NEAR(st.sun_elevation_deg, 50.0 + 23.44, 1e-3);
    CHECK_NEAR(length3(st.sun_direction), 1.0, 1e-5);
    // The summer sun is already up at the equinox's sunrise, and rises north of east.
    CHECK(matm_celestial_at(&s, 0, &st) == MATM_OK);
    CHECK(st.sun_elevation_deg > 10.0f);
    CHECK(st.sun_direction[2] < 0.0f);
    s.declination_deg = -23.44f;  // midwinter
    CHECK(matm_celestial_at(&s, 6000, &st) == MATM_OK);
    CHECK_NEAR(st.sun_elevation_deg, 50.0 - 23.44, 1e-3);
    CHECK(matm_celestial_at(&s, 0, &st) == MATM_OK);
    CHECK(st.sun_elevation_deg < -10.0f);
}

void test_moon() {
    matm_celestial_settings s = world();
    // Day d's midnight is phase d / cycle.
    CHECK_NEAR(matm_moon_phase(&s, 0, 18000), 0.0, 1e-6);
    CHECK_NEAR(matm_moon_phase(&s, 2, 18000), 0.25, 1e-6);
    CHECK_NEAR(matm_moon_phase(&s, 4, 18000), 0.5, 1e-6);
    CHECK_NEAR(matm_moon_phase(&s, 12, 18000), 0.5, 1e-6);  // the month repeats
    CHECK_NEAR(matm_moon_illuminated(0.0f), 0.0, 1e-6);
    CHECK_NEAR(matm_moon_illuminated(0.25f), 0.5, 1e-6);
    CHECK_NEAR(matm_moon_illuminated(0.5f), 1.0, 1e-6);
    CHECK_NEAR(matm_moon_brightness(0.5f), 1.0, 1e-5);
    // The opposition surge: a quarter moon gives about a tenth of a full one, not half.
    CHECK(matm_moon_brightness(0.25f) > 0.05f && matm_moon_brightness(0.25f) < 0.15f);
    CHECK(matm_moon_brightness(0.0f) < 1e-3f);
    CHECK_NEAR(matm_moon_elongation(0.5f), kPi, 1e-6);
    matm_celestial_state st{};
    // Full moon at midnight: opposite the sun, highest in the sky.
    CHECK(matm_celestial_at(&s, 4 * 24000 + 18000, &st) == MATM_OK);
    CHECK_NEAR(dot3(st.sun_direction, st.moon_direction), -1.0, 1e-5);
    CHECK(st.moon_direction[1] > 0.7f);
    CHECK_NEAR(st.moon_brightness, 1.0, 1e-5);
    // First quarter at dusk: a quarter turn behind the sun, high in the south.
    CHECK(matm_celestial_at(&s, 2 * 24000 + 12000, &st) == MATM_OK);
    CHECK_NEAR(dot3(st.sun_direction, st.moon_direction), std::cos(st.moon_elongation), 1e-5);
    CHECK(st.moon_direction[1] > 0.5f);
    // A fractional month keeps running across its boundary.
    s.moon_cycle_days = 29.530588;
    s.moon_epoch_days = 0.0;
    float before = matm_moon_phase(&s, 29, 12000), after = matm_moon_phase(&s, 29, 13000);
    CHECK(before > 0.99f && after < 0.01f);
}

void test_clock() {
    matm_celestial_settings s = world();
    matm_clock c{};
    CHECK(matm_clock_init(&c, &s, 0) == MATM_OK);
    CHECK(c.speed == 1.0f && c.frozen == 0);
    // 10 ticks a second: a 144 Hz frame is 0.069 of a tick, and the fractions add up.
    for (int i = 0; i < 1440; i++) CHECK(matm_clock_advance(&c, &s, 1.0f / 144.0f) == MATM_OK);
    CHECK(matm_clock_total(&c) >= 99 && matm_clock_total(&c) <= 100);
    CHECK(c.sub_tick >= 0.0f && c.sub_tick < 1.0f);
    CHECK(matm_clock_set(&c, &s, 23990) == MATM_OK);
    CHECK(c.sub_tick == 0.0f);
    CHECK(matm_clock_advance(&c, &s, 2.0f) == MATM_OK);  // across midnight
    CHECK(matm_clock_total(&c) == 24010);
    c.frozen = 1;
    CHECK(matm_clock_advance(&c, &s, 100.0f) == MATM_OK);
    CHECK(matm_clock_total(&c) == 24010);
    c.frozen = 0;
    CHECK(matm_clock_set_speed(&c, &s, 2.0f) == MATM_OK);
    CHECK(matm_clock_advance(&c, &s, 1.0f) == MATM_OK);
    CHECK(matm_clock_total(&c) == 24030);
    CHECK(matm_clock_set_speed(&c, &s, -1.0f) == MATM_ERR_ARG);
    CHECK(matm_clock_set_speed(&c, &s, 1001.0f) == MATM_ERR_ARG);
    CHECK(matm_clock_set_speed(&c, &s, std::numeric_limits<float>::quiet_NaN()) == MATM_ERR_ARG);
    CHECK(c.speed == 2.0f);
    CHECK(matm_clock_advance(&c, &s, -1.0f) == MATM_ERR_ARG);
    CHECK(matm_clock_advance(&c, &s, std::numeric_limits<float>::infinity()) == MATM_ERR_ARG);
    CHECK(matm_clock_set_time_of_day(&c, &s, 6000) == MATM_OK);
    CHECK(matm_clock_total(&c) == 24000 + 6000);
    CHECK(matm_clock_set_time_of_day(&c, &s, -1) == MATM_OK);  // wrapped into the day
    CHECK(matm_clock_total(&c) == 24000 + 23999);
    // The end of time.
    int64_t last = matm_clock_max_total(&s);
    CHECK(last == (s.max_day + 1) * 24000 - 1);
    CHECK(matm_clock_set(&c, &s, last + 1) == MATM_ERR_RANGE);
    CHECK(matm_clock_set(&c, &s, -1) == MATM_ERR_RANGE);
    CHECK(matm_clock_set(&c, &s, last) == MATM_OK);
    CHECK(matm_clock_set_speed(&c, &s, 1.0f) == MATM_OK);
    CHECK(matm_clock_advance(&c, &s, 1.0f) == MATM_ERR_RANGE);
    CHECK(matm_clock_total(&c) == last);
    CHECK(matm_clock_init(&c, &s, last + 1) == MATM_ERR_RANGE);
    CHECK(matm_clock_init(nullptr, &s, 0) == MATM_ERR_ARG);
    CHECK(matm_clock_total(nullptr) == 0);
}

void test_nudge() {
    matm_celestial_settings s = world();
    matm_clock c{};
    CHECK(matm_clock_init(&c, &s, 1000) == MATM_OK);
    // A small error converges by a tenth of itself.
    CHECK(matm_clock_nudge(&c, &s, 1100, 200, 0.10f) == MATM_OK);
    CHECK(matm_clock_total(&c) == 1010);
    // A tiny one still makes progress.
    CHECK(matm_clock_set(&c, &s, 1000) == MATM_OK);
    CHECK(matm_clock_nudge(&c, &s, 1002, 200, 0.10f) == MATM_OK);
    CHECK(matm_clock_total(&c) == 1001);
    CHECK(matm_clock_nudge(&c, &s, 1001, 200, 0.10f) == MATM_OK);
    CHECK(matm_clock_total(&c) == 1001);
    // A large one snaps.
    CHECK(matm_clock_nudge(&c, &s, 9000, 200, 0.10f) == MATM_OK);
    CHECK(matm_clock_total(&c) == 9000);
    // Across midnight it converges forward, and the day follows the authority's.
    CHECK(matm_clock_set(&c, &s, 23950) == MATM_OK);
    CHECK(matm_clock_nudge(&c, &s, 24050, 200, 0.10f) == MATM_OK);
    CHECK(matm_clock_total(&c) == 23960);
    CHECK(matm_clock_set(&c, &s, 23999) == MATM_OK);
    CHECK(matm_clock_nudge(&c, &s, 24010, 200, 0.50f) == MATM_OK);
    CHECK(matm_clock_total(&c) == 24005);
    // Ahead of an authority on its first ticks: no day before day 0.
    CHECK(matm_clock_set(&c, &s, 23990) == MATM_OK);
    CHECK(matm_clock_nudge(&c, &s, 5, 200, 0.10f) == MATM_OK);
    CHECK(matm_clock_total(&c) == 5);
    CHECK(matm_clock_nudge(&c, &s, -1, 200, 0.10f) == MATM_ERR_RANGE);
    CHECK(matm_clock_nudge(&c, &s, 5, -1, 0.10f) == MATM_ERR_ARG);
    CHECK(matm_clock_nudge(&c, &s, 5, 200, 0.0f) == MATM_ERR_ARG);
}

matm_track_key key(float x, float r, float g, float b, int32_t ease) {
    matm_track_key k{};
    k.x = x;
    k.value[0] = r;
    k.value[1] = g;
    k.value[2] = b;
    k.ease = ease;
    return k;
}

void test_tracks() {
    matm_track t{};
    t.key_count = 3;
    t.keys[0] = key(-10.0f, 0.0f, 1.0f, 2.0f, MATM_EASE_LINEAR);
    t.keys[1] = key(0.0f, 1.0f, 2.0f, 4.0f, MATM_EASE_LINEAR);
    t.keys[2] = key(10.0f, 3.0f, 2.0f, 0.0f, MATM_EASE_SMOOTH);
    float v[3];
    CHECK(matm_track_eval(&t, -50.0f, v) == MATM_OK);
    CHECK(v[0] == 0.0f && v[1] == 1.0f && v[2] == 2.0f);
    CHECK(matm_track_eval(&t, 50.0f, v) == MATM_OK);
    CHECK(v[0] == 3.0f && v[1] == 2.0f && v[2] == 0.0f);
    CHECK(matm_track_eval(&t, -5.0f, v) == MATM_OK);
    CHECK_NEAR(v[0], 0.5, 1e-6);
    CHECK_NEAR(v[2], 3.0, 1e-6);
    CHECK(matm_track_eval(&t, 0.0f, v) == MATM_OK);  // exactly on a key
    CHECK(v[0] == 1.0f && v[2] == 4.0f);
    CHECK(matm_track_eval(&t, 2.5f, v) == MATM_OK);  // smoothstep(0.25) = 0.15625
    CHECK_NEAR(v[0], 1.0 + 2.0 * 0.15625, 1e-6);
    CHECK(matm_track_eval(&t, 5.0f, v) == MATM_OK);
    CHECK_NEAR(v[0], 2.0, 1e-6);
    // Linear in the sine: half-way in height between the horizon and 90 degrees is at 30 degrees.
    matm_track sine{};
    sine.key_count = 2;
    sine.keys[0] = key(0.0f, 0.0f, 0.0f, 0.0f, MATM_EASE_LINEAR);
    sine.keys[1] = key(90.0f, 1.0f, 0.0f, 0.0f, MATM_EASE_LINEAR_SINE);
    CHECK(matm_track_eval(&sine, 30.0f, v) == MATM_OK);
    CHECK_NEAR(v[0], 0.5, 1e-6);
    // One key is a constant.
    matm_track one{};
    one.key_count = 1;
    one.keys[0] = key(0.0f, 7.0f, 8.0f, 9.0f, 99);  // the first key's ease is ignored
    CHECK(matm_track_eval(&one, 123.0f, v) == MATM_OK);
    CHECK(v[0] == 7.0f && v[2] == 9.0f);
    matm_track bad = t;
    bad.key_count = 0;
    CHECK(matm_track_eval(&bad, 0.0f, v) == MATM_ERR_ARG);
    bad = t;
    bad.keys[2].x = 0.0f;  // not increasing
    CHECK(matm_track_eval(&bad, 0.0f, v) == MATM_ERR_ARG);
    CHECK(error_mentions("increase"));
    bad = t;
    bad.keys[1].ease = 7;
    CHECK(matm_track_eval(&bad, 0.0f, v) == MATM_ERR_ARG);
    CHECK(matm_track_eval(&t, std::numeric_limits<float>::quiet_NaN(), v) == MATM_ERR_ARG);
    CHECK(matm_track_eval(nullptr, 0.0f, v) == MATM_ERR_ARG);
}

void test_sky() {
    matm_celestial_settings s = world();
    matm_sky_settings sky{};
    sky.ambient.key_count = 3;
    sky.ambient.keys[0] = key(-50.0f, 0.15f, 0, 0, MATM_EASE_LINEAR);
    sky.ambient.keys[1] = key(0.0f, 0.3f, 0, 0, MATM_EASE_LINEAR_SINE);
    sky.ambient.keys[2] = key(15.0f, 1.0f, 0, 0, MATM_EASE_LINEAR);
    sky.zenith.key_count = 2;
    sky.zenith.keys[0] = key(-18.0f, 0.0f, 0.0f, 0.0f, MATM_EASE_LINEAR);
    sky.zenith.keys[1] = key(10.0f, 0.5f, 0.8f, 0.9f, MATM_EASE_SMOOTH);
    sky.horizon = sky.zenith;
    sky.moonlit_zenith[0] = sky.moonlit_zenith[1] = sky.moonlit_zenith[2] = 0.2f;
    sky.moonlit_horizon[0] = sky.moonlit_horizon[1] = sky.moonlit_horizon[2] = 0.4f;
    sky.moon_rise_low = -0.05f;
    sky.moon_rise_high = 0.2f;
    matm_celestial_state c{};
    matm_sky_state out{};
    // Noon: full ambient, the day key.
    CHECK(matm_celestial_at(&s, 6000, &c) == MATM_OK);
    CHECK(matm_sky_at(&sky, &c, &out) == MATM_OK);
    CHECK_NEAR(out.ambient, 1.0, 1e-6);
    CHECK_NEAR(out.zenith[1], 0.8, 1e-6);
    // Sunrise: the horizon's ambient.
    CHECK(matm_celestial_at(&s, 0, &c) == MATM_OK);
    CHECK(matm_sky_at(&sky, &c, &out) == MATM_OK);
    CHECK_NEAR(out.ambient, 0.3, 1e-5);
    // Midnight under the full moon: the moonlit night. Under the new moon: the dark one.
    CHECK(matm_celestial_at(&s, 4 * 24000 + 18000, &c) == MATM_OK);
    CHECK(matm_sky_at(&sky, &c, &out) == MATM_OK);
    CHECK_NEAR(out.moon_light, 1.0, 1e-5);
    CHECK_NEAR(out.zenith[0], 0.2, 1e-5);
    CHECK_NEAR(out.horizon[0], 0.4, 1e-5);
    CHECK_NEAR(out.ambient, 0.15, 1e-5);
    CHECK(matm_celestial_at(&s, 18000, &c) == MATM_OK);
    CHECK(matm_sky_at(&sky, &c, &out) == MATM_OK);
    CHECK(out.moon_light < 1e-3f);
    CHECK(out.zenith[0] < 1e-3f);
    sky.moon_rise_low = 0.3f;
    CHECK(matm_sky_at(&sky, &c, &out) == MATM_ERR_ARG);
    CHECK(matm_sky_at(nullptr, &c, &out) == MATM_ERR_ARG);
}

matm_fog_settings haze() {
    matm_fog_settings s{};
    CHECK(matm_fog_settings_default(&s) == MATM_OK);
    s.layers[0].density = 0.004f;
    s.layers[0].base_height = 64.0f;
    s.layers[0].falloff_above = 1.0f / 40.0f;
    s.layers[0].falloff_below = 1.0f / 10.0f;
    return s;
}

matm_fog_frame clear_frame() {
    matm_fog_frame f{};
    f.eye_height = 80.0f;
    f.exposure = 1.0f;
    f.haze_scale = 1.0f;
    f.color[0] = 0.6f;
    f.color[1] = 0.8f;
    f.color[2] = 0.9f;
    f.sun_direction[1] = 1.0f;
    f.aureole_width = 0.25f;
    return f;
}

// The layer's optical depth by brute force: 20000 midpoint samples of the density.
double numeric_depth(const matm_fog_settings& s, const matm_fog_frame& f, const float to[3]) {
    double dist = length3(to);
    double start = s.start_distance;
    if (dist <= start) return 0.0;
    const int n = 20000;
    double sum = 0.0;
    for (int i = 0; i < n; i++) {
        double d = start + (dist - start) * (i + 0.5) / n;
        double y = f.eye_height + to[1] * d / dist;
        for (const matm_fog_layer& l : s.layers) {
            double h = y - l.base_height;
            sum += double(l.density) * f.haze_scale * std::exp(h >= 0 ? -double(l.falloff_above) * h : double(l.falloff_below) * h);
        }
    }
    return sum * (dist - start) / n;
}

void test_fog_layers() {
    matm_fog_settings s = haze();
    matm_fog_frame f = clear_frame();
    const float rays[][3] = {
        {300.0f, 0.0f, 0.0f},      // level
        {300.0f, 0.001f, 0.0f},    // all but level
        {200.0f, 150.0f, 100.0f},  // climbing out of the layer
        {100.0f, -60.0f, 50.0f},   // down through the base into the thin air under it
        {0.0f, -200.0f, 0.0f},     // straight down
        {0.0f, 400.0f, 0.0f},      // straight up
        {2000.0f, 30.0f, -900.0f}, // far
    };
    for (const auto& ray : rays) {
        float closed = matm_fog_layer_depth(&s, &f, ray);
        double brute = numeric_depth(s, f, ray);
        CHECK_NEAR(closed, brute, 1e-3 + 2e-3 * brute);
    }
    // Two layers add, the frame scales them, and the start distance skips the near air.
    s.layers[1] = s.layers[0];
    s.layers[1].base_height = 200.0f;
    s.layers[1].density = 0.001f;
    f.haze_scale = 0.5f;
    s.start_distance = 80.0f;
    for (const auto& ray : rays) {
        float closed = matm_fog_layer_depth(&s, &f, ray);
        double brute = numeric_depth(s, f, ray);
        CHECK_NEAR(closed, brute, 1e-3 + 2e-3 * brute);
    }
    const float near_ray[3] = {50.0f, 10.0f, 0.0f};
    CHECK(matm_fog_layer_depth(&s, &f, near_ray) == 0.0f);
    // An eye far below the base: the layer is gone, not exploded.
    f.eye_height = -300.0f;
    const float cave[3] = {100.0f, 0.0f, 0.0f};
    float deep = matm_fog_layer_depth(&s, &f, cave);
    CHECK(deep >= 0.0f && deep < 1e-6f);
    CHECK(matm_fog_layer_depth(nullptr, &f, cave) < 0.0f);
}

void test_fog_eval() {
    matm_fog_settings s = haze();
    matm_fog_frame f = clear_frame();
    float t = 0.0f, light[3];
    // Height fog alone, no sunset: the air's light is the clear horizon's.
    const float ray[3] = {400.0f, 20.0f, 0.0f};
    CHECK(matm_fog_eval(&s, &f, ray, &t, light) == MATM_OK);
    float depth = matm_fog_layer_depth(&s, &f, ray);
    CHECK_NEAR(t, std::exp(-depth), 1e-5);
    for (int i = 0; i < 3; i++) CHECK_NEAR(light[i], f.color[i] * (1.0f - t), 1e-5);
    // The tint colours it.
    s.haze_tint[0] = 0.5f;
    CHECK(matm_fog_eval(&s, &f, ray, &t, light) == MATM_OK);
    CHECK_NEAR(light[0], 0.5f * f.color[0] * (1.0f - t), 1e-5);
    s.haze_tint[0] = 1.0f;
    // A layer never hides more than its max opacity.
    s.layers[0].max_opacity = 0.4f;
    const float long_ray[3] = {50000.0f, 0.0f, 0.0f};
    CHECK(matm_fog_eval(&s, &f, long_ray, &t, light) == MATM_OK);
    CHECK_NEAR(t, 0.6, 1e-6);
    s.layers[0].max_opacity = 1.0f;
    // No haze this frame: untouched.
    f.haze_scale = 0.0f;
    CHECK(matm_fog_eval(&s, &f, ray, &t, light) == MATM_OK);
    CHECK(t == 1.0f && light[0] == 0.0f && light[1] == 0.0f && light[2] == 0.0f);
    // The medium alone: Beer-Lambert to its depth, in its own colour.
    f.medium_density = 0.02f;
    f.medium_depth = 100.0f;
    f.medium_color[0] = 0.3f;
    f.medium_color[1] = 0.35f;
    f.medium_color[2] = 0.4f;
    const float short_ray[3] = {30.0f, 0.0f, 40.0f};
    CHECK(matm_fog_eval(&s, &f, short_ray, &t, light) == MATM_OK);
    CHECK_NEAR(t, std::exp(-0.02 * 50.0), 1e-6);
    CHECK_NEAR(light[1], 0.35 * (1.0 - std::exp(-0.02 * 50.0)), 1e-6);
    CHECK(matm_fog_eval(&s, &f, long_ray, &t, light) == MATM_OK);
    CHECK_NEAR(t, std::exp(-2.0), 1e-6);  // no deeper than medium_depth
    // The far dissolve: a cylinder by default, so height does not count ...
    f.medium_density = 0.0f;
    f.distance_start = 100.0f;
    f.distance_end = 200.0f;
    const float high[3] = {50.0f, 500.0f, 0.0f};
    CHECK(matm_fog_eval(&s, &f, high, &t, light) == MATM_OK);
    CHECK(t == 1.0f);
    // ... a sphere when asked ...
    f.flags = MATM_FOG_SPHERICAL;
    CHECK(matm_fog_eval(&s, &f, high, &t, light) == MATM_OK);
    CHECK(t == 0.0f);
    for (int i = 0; i < 3; i++) CHECK_NEAR(light[i], f.color[i], 1e-6);
    f.flags = 0;
    // ... and half-way it is half sky.
    const float mid[3] = {150.0f, 0.0f, 0.0f};
    CHECK(matm_fog_eval(&s, &f, mid, &t, light) == MATM_OK);
    CHECK_NEAR(t, 0.5, 1e-6);
    CHECK_NEAR(light[0], 0.5 * f.color[0], 1e-6);
    // The dissolve goes into the VEILED sky when the medium is on.
    f.medium_density = 0.02f;
    const float gone[3] = {250.0f, 0.0f, 0.0f};
    CHECK(matm_fog_eval(&s, &f, gone, &t, light) == MATM_OK);
    CHECK(t == 0.0f);
    double veil = std::exp(-2.0);
    CHECK_NEAR(light[0], f.color[0] * veil + 0.3 * (1.0 - veil), 1e-6);
    f.medium_density = 0.0f;
    f.distance_end = 0.0f;
    f.distance_start = 0.0f;
    // The evening: gold toward the sun, none opposite; the aureole brightens the sun's side.
    f.sun_direction[0] = 1.0f;
    f.sun_direction[1] = 0.0f;
    f.sunset_gold[0] = 1.0f;
    f.sunset_gold[1] = 0.42f;
    f.sunset_gold[2] = 0.18f;
    f.sunset_coverage = 0.3f;
    f.haze_scale = 1.0f;
    const float sunward[3] = {5000.0f, 0.0f, 0.0f}, away[3] = {-5000.0f, 0.0f, 0.0f};
    float toward_light[3], away_light[3], ts = 0.0f, ta = 0.0f;
    CHECK(matm_fog_eval(&s, &f, sunward, &ts, toward_light) == MATM_OK);
    CHECK(matm_fog_eval(&s, &f, away, &ta, away_light) == MATM_OK);
    CHECK_NEAR(ts, ta, 1e-6);
    CHECK_NEAR(toward_light[0], 1.0 * (1.0 - ts), 1e-4);
    CHECK_NEAR(toward_light[2], 0.18 * (1.0 - ts), 1e-4);
    CHECK_NEAR(away_light[2], f.color[2] * (1.0 - ta), 1e-4);
    f.aureole[0] = 0.2f;
    float glow[3];
    CHECK(matm_fog_eval(&s, &f, sunward, &ts, glow) == MATM_OK);
    CHECK_NEAR(glow[0] - toward_light[0], 0.2 * (1.0 - ts), 1e-4);
    // The Earth's shadow stands opposite the sun.
    f.aureole[0] = 0.0f;
    f.sunset_gold[0] = f.sunset_gold[1] = f.sunset_gold[2] = 0.0f;
    f.twilight_band = 1.0f;
    f.earth_shadow_height = 0.2f;
    f.earth_shadow[0] = 0.1f;
    f.earth_shadow[1] = 0.1f;
    f.earth_shadow[2] = 0.2f;
    CHECK(matm_fog_eval(&s, &f, away, &ta, away_light) == MATM_OK);
    CHECK_NEAR(away_light[0], (f.color[0] * 0.15 + 0.1 * 0.85) * (1.0 - ta), 1e-4);
    CHECK(matm_fog_eval(&s, &f, sunward, &ts, toward_light) == MATM_OK);
    CHECK_NEAR(toward_light[0], f.color[0] * (1.0 - ts), 1e-4);
}

void test_fog_block_and_errors() {
    matm_fog_settings s = haze();
    matm_fog_frame f = clear_frame();
    f.eye[0] = 1.0f;
    f.eye[1] = 2.0f;
    f.eye[2] = 3.0f;
    f.distance_start = 10.0f;
    f.distance_end = 20.0f;
    f.exposure = 0.82f;
    f.sun_direction[0] = 3.0f;
    f.sun_direction[1] = 0.0f;
    f.sun_direction[2] = 4.0f;
    s.start_distance = 48.0f;
    float b[MATM_FOG_BLOCK_FLOATS];
    CHECK(matm_fog_block(&s, &f, b) == MATM_OK);
    CHECK(b[0] == 1.0f && b[1] == 2.0f && b[2] == 3.0f && b[3] == 48.0f);
    CHECK(b[4] == 10.0f && b[5] == 20.0f && b[6] == 0.0f && b[7] == 0.82f);
    CHECK(b[11] == 1.0f);                   // mixes on screen
    CHECK(b[12] == 0.004f && b[13] == 16.0f);  // the eye is 16 above the layer's base
    CHECK(b[16] == 0.0f);                   // layer B is off
    CHECK(b[22] == 1.0f && b[23] == 1.0f);  // a layer is on
    CHECK_NEAR(b[32], 0.6, 1e-6);           // the sun's compass direction, unit
    CHECK_NEAR(b[33], 0.8, 1e-6);
    CHECK(b[55] == 1.0f);                   // no medium: the sky is not veiled
    CHECK(b[57] == 0.0f);                   // the tone curve: ACES (the old reserved 0)
    f.tone_mapper = 1;
    CHECK(matm_fog_block(&s, &f, b) == MATM_OK);
    CHECK(b[57] == 1.0f);                   // AgX
    f.tone_mapper = 0;
    f.flags = MATM_FOG_SPHERICAL | MATM_FOG_SCENE_MIX;
    f.haze_scale = 0.0f;
    CHECK(matm_fog_block(&s, &f, b) == MATM_OK);
    CHECK(b[6] == 1.0f && b[11] == 0.0f && b[12] == 0.0f && b[22] == 0.0f && b[23] == 0.0f);
    f.medium_density = 0.1f;
    f.medium_depth = 10.0f;
    CHECK(matm_fog_block(&s, &f, b) == MATM_OK);
    CHECK(b[22] == 0.0f && b[23] == 1.0f);
    CHECK_NEAR(b[55], std::exp(-1.0), 1e-6);
    matm_fog_frame bad = f;
    bad.exposure = 0.0f;
    CHECK(matm_fog_block(&s, &bad, b) == MATM_ERR_ARG);
    CHECK(error_mentions("exposure"));
    bad = f;
    bad.tone_mapper = 2;
    CHECK(matm_fog_block(&s, &bad, b) == MATM_ERR_ARG);
    CHECK(error_mentions("tone_mapper"));
    bad = f;
    bad.flags = 64;
    CHECK(matm_fog_block(&s, &bad, b) == MATM_ERR_ARG);
    bad = f;
    bad.medium_density = -1.0f;
    CHECK(matm_fog_block(&s, &bad, b) == MATM_ERR_ARG);
    matm_fog_settings bad_s = s;
    bad_s.layers[1].falloff_above = 0.0f;
    CHECK(matm_fog_block(&bad_s, &f, b) == MATM_ERR_ARG);
    bad_s = s;
    bad_s.layers[0].max_opacity = 1.5f;
    CHECK(matm_fog_block(&bad_s, &f, b) == MATM_ERR_ARG);
    CHECK(matm_fog_block(&s, &f, nullptr) == MATM_ERR_ARG);
    // The buffer needs GL, which this process never loads.
    CHECK(matm_fog_create(0) == nullptr);
    CHECK(error_mentions("GL"));
    CHECK(matm_fog_create(-1) == nullptr);
    CHECK(matm_fog_update(nullptr, &f) == MATM_ERR_ARG);
    CHECK(matm_fog_attach(nullptr, 1) == MATM_ERR_ARG);
    CHECK(matm_fog_buffer(nullptr) == 0);
    matm_fog_destroy(nullptr);
}

// The native model mirrors the horizon's shapes from the GLSL the sky is drawn with.
void test_glsl_mirror() {
    std::ifstream in(MASON_SHADER_ROOT "/sky/painted_horizon.glsl");
    CHECK(in.good());
    std::stringstream text;
    text << in.rdbuf();
    std::string glsl = text.str();
    CHECK(glsl.find("const float SUNSET_SOFTNESS = 0.3;") != std::string::npos);
    CHECK(glsl.find("const float SUNSET_H_AWAY = 0.06;") != std::string::npos);
    CHECK(glsl.find("const float SUNSET_H_SUN = 0.35;") != std::string::npos);
    CHECK(glsl.find("const vec3 SUNSET_GOLD_LOW = vec3(1.0, 0.42, 0.18);") != std::string::npos);
    CHECK(glsl.find("const vec3 SUNSET_GOLD_HIGH = vec3(1.0, 0.80, 0.48);") != std::string::npos);
    // ... and the block the shader declares has the rows the packer writes, in order.
    std::ifstream fog_in(MASON_SHADER_ROOT "/atmosphere/fog.glsl");
    CHECK(fog_in.good());
    std::stringstream fog_text;
    fog_text << fog_in.rdbuf();
    std::string fog = fog_text.str();
    const char* rows[] = {"mfEye", "mfDistance", "mfColor", "mfLayerA", "mfLayerB", "mfLayerLimit", "mfHazeTint",
                          "mfSun", "mfSunFlat", "mfSunsetGold", "mfEarthShadow", "mfAureole", "mfMedium", "mfSkyVeil",
                          "mfMediumDepth", "mfReserved"};
    size_t at = fog.find("uniform MasonFog {");
    CHECK(at != std::string::npos);
    size_t end = fog.find("};", at);
    int count = 0;
    for (const char* name : rows) {
        size_t found = fog.find(std::string("vec4 ") + name + ";", at);
        CHECK(found != std::string::npos && found < end && found > at);
        at = found;
        count++;
    }
    CHECK(count * 4 == MATM_FOG_BLOCK_FLOATS);
}

}  // namespace

int main() {
    test_handshake_and_defaults();
    test_sun_path();
    test_seasons();
    test_moon();
    test_clock();
    test_nudge();
    test_tracks();
    test_sky();
    test_fog_layers();
    test_fog_eval();
    test_fog_block_and_errors();
    test_glsl_mirror();
    if (failures != 0) {
        std::fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    std::printf("atmosphere: ok\n");
    return 0;
}
