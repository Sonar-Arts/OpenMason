// Mason atmosphere (matm_*, OpenMason #125): the celestial cycle, the clock, the sky's light and the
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

// A whole sky: every ramp in degrees or in the sun's y, as the header says.
matm_sky_settings evening_sky() {
    matm_sky_settings sky{};
    sky.ambient.key_count = 3;
    sky.ambient.keys[0] = key(-50.0f, 0.15f, 0, 0, MATM_EASE_LINEAR);
    sky.ambient.keys[1] = key(0.0f, 0.3f, 0, 0, MATM_EASE_LINEAR_SINE);
    sky.ambient.keys[2] = key(15.0f, 1.0f, 0, 0, MATM_EASE_LINEAR);
    sky.zenith.key_count = 2;
    sky.zenith.keys[0] = key(-18.0f, 0.0f, 0.0f, 0.0f, MATM_EASE_LINEAR);
    sky.zenith.keys[1] = key(10.0f, 0.5f, 0.8f, 0.9f, MATM_EASE_SMOOTH);
    sky.horizon = sky.zenith;
    sky.exposure.key_count = 2;
    sky.exposure.keys[0] = key(-18.0f, 2.0f, 0, 0, MATM_EASE_LINEAR);
    sky.exposure.keys[1] = key(-6.0f, 0.0f, 0, 0, MATM_EASE_SMOOTH);
    sky.moonlit_exposure = 1.0f;
    for (int i = 0; i < 3; i++) {
        sky.moonlit_zenith[i] = 0.2f;
        sky.moonlit_horizon[i] = 0.4f;
        sky.sun_color_high[i] = 1.0f;
        sky.moon_color[i] = 1.0f;
        sky.afterglow[i] = i == 0 ? 0.6f : 0.2f;
    }
    sky.moon_rise_low = -0.05f;
    sky.moon_rise_high = 0.2f;
    sky.daylight = {0.0f, 10.0f};
    sky.night_adaptation = {-4.0f, -12.0f};
    sky.night_ambient = 0.1f;
    sky.moon_ambient = 0.2f;
    sky.night_ambient_deg = -18.0f;
    sky.sun_color_low[0] = 1.0f, sky.sun_color_low[1] = 0.5f, sky.sun_color_low[2] = 0.3f;
    sky.sun_color_golden[0] = 1.0f, sky.sun_color_golden[1] = 0.8f, sky.sun_color_golden[2] = 0.5f;
    sky.sun_golden_y = 0.2f;
    sky.sun_white_y = 0.5f;
    sky.sun_full_y = 0.02f;
    sky.key_switch_y = -0.05f;
    sky.moon_key = 0.6f;
    sky.moon_full_y = -0.1f;
    sky.golden_span_deg = 30.0f;
    sky.golden_coverage = 0.6f;
    sky.evening_cap = 0.15f;
    sky.afterglow_window = {{-14.0f, -5.0f}, {-2.0f, 10.0f}};
    sky.shadow_rise = 1.5f;
    sky.shadow_max_deg = 20.0f;
    sky.twilight_band = {{0.0f, -1.5f}, {-8.0f, -16.0f}};
    sky.painted = {{22.0f, 12.0f}, {-6.0f, -12.0f}};
    sky.aerosol_dusk = 1.3f;
    sky.aerosol_dawn = 0.75f;
    sky.aerosol_full_x = 0.5f;
    return sky;
}

matm_sky_state sky_at_tick(const matm_sky_settings& sky, int64_t tick) {
    matm_celestial_settings s = world();
    matm_celestial_state c{};
    matm_sky_state out{};
    CHECK(matm_celestial_at(&s, tick, &c) == MATM_OK);
    CHECK(matm_sky_at(&sky, &c, &out) == MATM_OK);
    return out;
}

const int64_t kFullMoonDay = 4 * 24000;

void test_sky() {
    matm_sky_settings sky = evening_sky();
    // Noon: full ambient, the day key, white sunlight, nothing of the evening.
    matm_sky_state noon = sky_at_tick(sky, 6000);
    CHECK_NEAR(noon.ambient, 1.0, 1e-6);
    CHECK_NEAR(noon.day_ambient, 1.0, 1e-6);
    CHECK_NEAR(noon.zenith[1], 0.8, 1e-6);
    CHECK_NEAR(noon.daylight, 1.0, 0.0);
    CHECK_NEAR(noon.exposure, 1.0, 1e-6);
    CHECK_NEAR(noon.sun_light[2], 1.0, 1e-6);
    CHECK_NEAR(noon.aerosol, 1.0, 1e-3);
    CHECK(noon.key_is_moon == 0 && noon.key_light[1] == noon.sun_light[1]);
    CHECK(noon.evening == 0.0f && noon.sunset_color[0] == 0.0f && noon.sunset_coverage == -0.3f);
    CHECK(noon.sun_glow[0] == 0.0f && noon.twilight_band == 0.0f && noon.earth_shadow_height == 0.0f);
    CHECK(noon.painted == 0.0f && noon.night_adaptation == 0.0f && noon.sea_horizon == 0.0f);
    // Sunset: the horizon's ambient, the gold at its height, low toward the sun.
    matm_sky_state dusk = sky_at_tick(sky, 12000);
    CHECK_NEAR(dusk.ambient, 0.3, 1e-4);
    CHECK_NEAR(dusk.sunset_coverage, 0.6, 1e-4);
    CHECK_NEAR(dusk.sunset_color[0], 1.0, 1e-4);
    CHECK_NEAR(dusk.sunset_color[2], 0.18, 1e-4);
    CHECK_NEAR(dusk.evening, 0.15, 1e-6);  // capped
    CHECK_NEAR(dusk.horizon[0], dusk.clear_horizon[0] + (1.0 - dusk.clear_horizon[0]) * 0.6, 1e-4);
    CHECK(dusk.painted == 1.0f);
    CHECK_NEAR(dusk.sun_color[1], 0.5, 1e-3);
    CHECK_NEAR(dusk.aerosol, 1.3, 1e-5);
    CHECK_NEAR(dusk.aureole_width, 0.25 * 1.3, 1e-5);
    CHECK_NEAR(dusk.aureole[1], 0.8 * dusk.sun_color[1] * 0.4, 1e-6);
    // Dawn mirrors it in cleaner air.
    matm_sky_state dawn = sky_at_tick(sky, 0);
    CHECK_NEAR(dawn.sunset_coverage, dusk.sunset_coverage, 1e-3);
    CHECK_NEAR(dawn.aerosol, 0.75, 1e-5);
    CHECK_NEAR(dawn.sun_glow[0] / dawn.aerosol, dusk.sun_glow[0] / dusk.aerosol, 1e-4);
    // The gold's angle is the sun's round its circle, not its elevation: at 40 degrees north the sun
    // 30 degrees round its circle stands 22.5 up. The gold is gone just outside, there just inside.
    matm_celestial_settings s = world();
    matm_celestial_state c{};
    CHECK(matm_celestial_at(&s, 12000, &c) == MATM_OK);
    double edge = std::asin(std::cos(40.0 * kPi / 180.0) * 0.5) * 180.0 / kPi;
    matm_sky_state out{};
    c.sun_elevation_deg = static_cast<float>(edge + 0.05);
    CHECK(matm_sky_at(&sky, &c, &out) == MATM_OK);
    CHECK(out.sunset_color[0] == 0.0f);
    c.sun_elevation_deg = static_cast<float>(edge - 0.05);
    CHECK(matm_sky_at(&sky, &c, &out) == MATM_OK);
    CHECK(out.sunset_color[0] > 0.0f && out.sunset_color[0] < 0.01f);
    // Twilight: the Earth's shadow stands 1.5 degrees up per degree the sun is down, 20 at most.
    c.sun_elevation_deg = -4.0f;
    CHECK(matm_sky_at(&sky, &c, &out) == MATM_OK);
    CHECK_NEAR(out.earth_shadow_height, std::sin(6.0 * kPi / 180.0), 1e-6);
    CHECK(out.twilight_band == 1.0f);
    CHECK(out.earth_shadow[2] == out.clear_horizon[2]);
    c.sun_elevation_deg = -40.0f;
    CHECK(matm_sky_at(&sky, &c, &out) == MATM_OK);
    CHECK_NEAR(out.earth_shadow_height, std::sin(20.0 * kPi / 180.0), 1e-6);
    // Midnight under the full moon: the moonlit night. Under the new moon: the dark one.
    matm_sky_state full = sky_at_tick(sky, kFullMoonDay + 18000);
    CHECK_NEAR(full.moon_light, 1.0, 1e-5);
    CHECK_NEAR(full.zenith[0], 0.2, 1e-5);
    CHECK_NEAR(full.horizon[0], 0.4, 1e-5);
    CHECK_NEAR(full.day_ambient, 0.15, 1e-5);
    CHECK_NEAR(full.ambient, 0.3, 1e-5);
    CHECK_NEAR(full.exposure, 2.0, 1e-4);
    CHECK(full.night_adaptation == 1.0f && full.daylight == 0.0f);
    CHECK(full.key_is_moon == 1);
    CHECK_NEAR(full.key_light[0], 0.6, 1e-5);
    CHECK(full.key_direction[1] == full.moon_direction[1]);
    CHECK(full.sun_light[0] == 0.0f);
    matm_sky_state dark = sky_at_tick(sky, 18000);
    CHECK(dark.moon_light < 1e-3f);
    CHECK(dark.zenith[0] < 1e-3f);
    CHECK_NEAR(dark.ambient, 0.1, 1e-3);
    CHECK_NEAR(dark.exposure, 4.0, 1e-2);
}

void test_sky_errors() {
    matm_celestial_settings s = world();
    matm_celestial_state c{};
    matm_sky_state out{};
    CHECK(matm_celestial_at(&s, 6000, &c) == MATM_OK);
    auto refused = [&](auto change, const char* names) {
        matm_sky_settings sky = evening_sky();
        change(sky);
        CHECK(matm_sky_at(&sky, &c, &out) == MATM_ERR_ARG);
        CHECK(error_mentions(names));
    };
    refused([](matm_sky_settings& k) { k.moon_rise_low = 0.3f; }, "moon_rise_low");
    refused([](matm_sky_settings& k) { k.exposure.key_count = 0; }, "exposure");
    refused([](matm_sky_settings& k) { k.daylight.to = k.daylight.from; }, "daylight");
    refused([](matm_sky_settings& k) { k.painted.fall.to = k.painted.fall.from; }, "painted");
    refused([](matm_sky_settings& k) { k.night_ambient_deg = 0.0f; }, "night_ambient_deg");
    refused([](matm_sky_settings& k) { k.sun_golden_y = 0.6f; }, "sun_golden_y");
    refused([](matm_sky_settings& k) { k.moon_full_y = 0.0f; }, "moon_full_y");
    refused([](matm_sky_settings& k) { k.golden_span_deg = 0.0f; }, "golden_span_deg");
    refused([](matm_sky_settings& k) { k.evening_cap = std::nanf(""); }, "evening_cap");
    refused([](matm_sky_settings& k) { k.shadow_max_deg = 91.0f; }, "shadow_max_deg");
    refused([](matm_sky_settings& k) { k.aerosol_dawn = 0.0f; }, "aerosol");
    matm_sky_settings sky = evening_sky();
    CHECK(matm_sky_at(nullptr, &c, &out) == MATM_ERR_ARG);
    c.pole[1] = c.pole[2] = 0.0f;
    out.ambient = 7.0f;
    CHECK(matm_sky_at(&sky, &c, &out) == MATM_ERR_ARG);
    CHECK(error_mentions("pole"));
    CHECK(out.ambient == 7.0f);  // untouched on failure
}

void test_sky_veil() {
    matm_sky_state sky = sky_at_tick(evening_sky(), 12150);
    matm_sky_veil veil{};
    veil.grey[0] = veil.grey[1] = veil.grey[2] = 0.5f;
    veil.luminance[0] = 0.25f, veil.luminance[1] = 0.5f, veil.luminance[2] = 0.25f;
    veil.aureole = 1.0f;
    veil.sea_horizon = -0.5f;  // from high up: the sun still stands clear of the sea
    matm_sky_state out{};
    // A clear sky passes unchanged.
    CHECK(matm_sky_veiled(&sky, &veil, &out) == MATM_OK);
    CHECK(out.sea_horizon == -0.5f);
    out.sea_horizon = sky.sea_horizon;
    CHECK(std::memcmp(&out, &sky, sizeof(sky)) == 0);
    // The aureole goes as the sun sinks behind the sea's edge, and with the host's switch.
    veil.sea_horizon = 0.0f;
    CHECK(sky.sun_direction[1] < 0.0f);
    CHECK(matm_sky_veiled(&sky, &veil, &out) == MATM_OK);
    CHECK(out.aureole[0] > 0.0f && out.aureole[0] < sky.aureole[0]);
    veil.aureole = 0.0f;
    CHECK(matm_sky_veiled(&sky, &veil, &out) == MATM_OK);
    CHECK(out.aureole[0] == 0.0f && out.sun_glow[0] == sky.sun_glow[0]);
    // Overcast: what the sun paints dims, the colours go grey, the light on the world is the host's.
    veil.aureole = 1.0f;
    veil.overcast = 0.75f;
    veil.greying = 1.0f;
    CHECK(matm_sky_veiled(&sky, &veil, &out) == MATM_OK);
    CHECK_NEAR(out.sun_glow[0], 0.25 * sky.sun_glow[0], 1e-7);
    CHECK_NEAR(out.twilight_band, 0.25 * sky.twilight_band, 1e-7);
    double lum = 0.25 * sky.sunset_color[0] + 0.5 * sky.sunset_color[1] + 0.25 * sky.sunset_color[2];
    for (int i = 0; i < 3; i++) CHECK_NEAR(out.sunset_color[i], 0.5 * lum, 1e-6);
    CHECK_NEAR(out.earth_shadow[0], out.clear_horizon[0], 0.0);
    CHECK_NEAR(out.clear_sky_color[1], 0.5 * (out.clear_zenith[1] + out.clear_horizon[1]), 1e-6);
    CHECK(out.key_light[0] == sky.key_light[0] && out.ambient == sky.ambient && out.exposure == sky.exposure);
    // In place.
    matm_sky_state same = sky;
    CHECK(matm_sky_veiled(&same, &veil, &same) == MATM_OK);
    CHECK(std::memcmp(&same, &out, sizeof(out)) == 0);
    veil.overcast = 1.5f;
    CHECK(matm_sky_veiled(&sky, &veil, &out) == MATM_ERR_ARG);
    CHECK(error_mentions("overcast"));
    CHECK(matm_sky_veiled(nullptr, &veil, &out) == MATM_ERR_ARG);

    CHECK(matm_sea_horizon(0.0f, 1000.0f) == 0.0f);
    CHECK(matm_sea_horizon(-20.0f, 1000.0f) == 0.0f);
    CHECK_NEAR(matm_sea_horizon(1000.0f, 1000.0f), -std::sqrt(0.5), 1e-6);
}

void test_sunset_weight() {
    const float sun[3] = {1.0f, 0.0f, 0.0f};
    const float toward[3] = {1.0f, 0.0f, 0.0f}, opposite[3] = {-1.0f, 0.0f, 0.0f}, up[3] = {0.0f, 1.0f, 0.0f};
    CHECK_NEAR(matm_sunset_weight(0.6f, toward, sun), 1.0, 1e-6);
    CHECK_NEAR(matm_sunset_weight(0.6f, opposite, sun), 0.0, 1e-6);
    CHECK(matm_sunset_weight(0.6f, up, sun) < 0.01f);
    // One scale height up: 1/e of the horizon's, 0.35 toward the sun and 0.06 opposite.
    const float high[3] = {std::sqrt(1.0f - 0.35f * 0.35f), 0.35f, 0.0f};
    const float low[3] = {-std::sqrt(1.0f - 0.06f * 0.06f), 0.06f, 0.0f};
    CHECK_NEAR(matm_sunset_weight(2.0f, high, sun), std::exp(-1.0), 1e-5);
    CHECK_NEAR(matm_sunset_weight(2.0f, low, sun), std::exp(-1.0), 1e-5);
    CHECK(std::isnan(matm_sunset_weight(1.0f, nullptr, sun)));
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
    CHECK(matm_fog_block(&s, &f, nullptr, b) == MATM_OK);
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
    CHECK(matm_fog_block(&s, &f, nullptr, b) == MATM_OK);
    CHECK(b[57] == 1.0f);                   // AgX
    f.tone_mapper = 0;
    f.flags = MATM_FOG_SPHERICAL | MATM_FOG_SCENE_MIX;
    f.haze_scale = 0.0f;
    CHECK(matm_fog_block(&s, &f, nullptr, b) == MATM_OK);
    CHECK(b[6] == 1.0f && b[11] == 0.0f && b[12] == 0.0f && b[22] == 0.0f && b[23] == 0.0f);
    f.medium_density = 0.1f;
    f.medium_depth = 10.0f;
    CHECK(matm_fog_block(&s, &f, nullptr, b) == MATM_OK);
    CHECK(b[22] == 0.0f && b[23] == 1.0f);
    CHECK_NEAR(b[55], std::exp(-1.0), 1e-6);
    matm_fog_frame bad = f;
    bad.exposure = 0.0f;
    CHECK(matm_fog_block(&s, &bad, nullptr, b) == MATM_ERR_ARG);
    CHECK(error_mentions("exposure"));
    bad = f;
    bad.tone_mapper = 2;
    CHECK(matm_fog_block(&s, &bad, nullptr, b) == MATM_ERR_ARG);
    CHECK(error_mentions("tone_mapper"));
    bad = f;
    bad.flags = 64;
    CHECK(matm_fog_block(&s, &bad, nullptr, b) == MATM_ERR_ARG);
    bad = f;
    bad.medium_density = -1.0f;
    CHECK(matm_fog_block(&s, &bad, nullptr, b) == MATM_ERR_ARG);
    matm_fog_settings bad_s = s;
    bad_s.layers[1].falloff_above = 0.0f;
    CHECK(matm_fog_block(&bad_s, &f, nullptr, b) == MATM_ERR_ARG);
    bad_s = s;
    bad_s.layers[0].max_opacity = 1.5f;
    CHECK(matm_fog_block(&bad_s, &f, nullptr, b) == MATM_ERR_ARG);
    CHECK(matm_fog_block(&s, &f, nullptr, nullptr) == MATM_ERR_ARG);
    // The buffer needs GL, which this process never loads.
    CHECK(matm_fog_create(0) == nullptr);
    CHECK(error_mentions("GL"));
    CHECK(matm_fog_create(-1) == nullptr);
    CHECK(matm_fog_update(nullptr, &f, nullptr) == MATM_ERR_ARG);
    CHECK(matm_fog_attach(nullptr, 1) == MATM_ERR_ARG);
    CHECK(matm_fog_buffer(nullptr) == 0);
    matm_fog_destroy(nullptr);
}

// ---- Ground fog ----------------------------------------------------------------------------------

constexpr int kCells = 128;
constexpr float kCell = 8.0f;

// A country for the map: a wood of soft edges about (wood_x, wood_z) on rolling ground.
struct Country {
    double wood_x = 30.0, wood_z = -60.0, radius = 220.0, relief = 14.0;

    float coverage(int64_t cx, int64_t cz) const {
        double dx = (double(cx) + 0.5) * kCell - wood_x, dz = (double(cz) + 0.5) * kCell - wood_z;
        double edge = (radius - std::sqrt(dx * dx + dz * dz)) / 40.0 + 0.5;
        return float(std::min(1.0, std::max(0.0, edge)));
    }
    float height(int64_t cx, int64_t cz) const {
        double x = (double(cx) + 0.5) * kCell, z = (double(cz) + 0.5) * kCell;
        return float(80.0 + relief * std::sin(x / 70.0) * std::cos(z / 55.0) + 0.05 * x);
    }
};

int32_t fill(matm_fog_map* map, const Country& country, int64_t x, int64_t z, bool refill, int32_t* cells = nullptr) {
    matm_fog_map_fill out[MATM_FOG_MAP_FILLS];
    int32_t n = matm_fog_map_move(map, x, z, refill ? 1 : 0, out);
    CHECK(n >= 0 && n <= MATM_FOG_MAP_FILLS);
    for (int32_t i = 0; i < n; i++) {
        if (cells != nullptr) *cells += out[i].width * out[i].height;
        float* to = out[i].data;
        for (int64_t cz = out[i].z; cz < out[i].z + out[i].height; cz++) {
            for (int64_t cx = out[i].x; cx < out[i].x + out[i].width; cx++) {
                *to++ = country.coverage(cx, cz);
                *to++ = country.height(cx, cz);
            }
        }
    }
    CHECK(matm_fog_map_commit(map) == MATM_OK);
    return n;
}

matm_fog_settings ground_settings() {
    matm_fog_settings s{};
    CHECK(matm_fog_settings_default(&s) == MATM_OK);
    s.ground.density = 0.08f;
    s.ground.depth = 10.0f;
    s.ground.below = 6.0f;
    s.ground.haze = 24.0f;
    return s;
}

matm_fog_frame ground_frame(double x, double y, double z) {
    matm_fog_frame f = clear_frame();
    f.eye_x = x;
    f.eye_z = z;
    f.eye_height = float(y);
    f.ground_color[0] = 0.09f;
    f.ground_color[1] = 0.10f;
    f.ground_color[2] = 0.12f;
    f.ground_strength = 1.0f;
    return f;
}

double soft(double e0, double e1, double x) {
    double t = std::min(1.0, std::max(0.0, (x - e0) / (e1 - e0)));
    return t * t * (3.0 - 2.0 * t);
}

// How thick the fog is at a world point, from the country itself.
double thickness(const Country& c, const matm_fog_ground& g, double x, double y, double z) {
    double fx = x / kCell - 0.5, fz = z / kCell - 0.5, x0 = std::floor(fx), z0 = std::floor(fz);
    double coverage = 0.0, ground = 0.0;
    for (int dz = 0; dz < 2; dz++) {
        for (int dx = 0; dx < 2; dx++) {
            double w = (dx == 0 ? 1.0 - (fx - x0) : fx - x0) * (dz == 0 ? 1.0 - (fz - z0) : fz - z0);
            coverage += w * c.coverage(int64_t(x0) + dx, int64_t(z0) + dz);
            ground += w * c.height(int64_t(x0) + dx, int64_t(z0) + dz);
        }
    }
    double above = y - ground;
    return coverage * (1.0 - soft(0.0, g.depth, above)) * soft(-double(g.below), 0.0, above);
}

// The ground fog's transmittance by brute force: a step every eighth of a block.
double marched(const Country& c, const matm_fog_settings& s, const matm_fog_frame& f, const float dir[3], double dist) {
    const matm_fog_ground& g = s.ground;
    double reach = MATM_FOG_MAP_REACH * kCells * kCell, level = std::sqrt(double(dir[0]) * dir[0] + double(dir[2]) * dir[2]);
    double end = std::min(dist, reach / std::max(level, 0.05)), depth = 0.0;
    const double step = 0.125;
    for (double t = step / 2; t < end; t += step) {
        depth += step * thickness(c, g, f.eye_x + dir[0] * t, f.eye_height + dir[1] * t, f.eye_z + dir[2] * t)
                 * (1.0 - soft(0.75 * reach, reach, t * level));
    }
    double haze = thickness(c, g, f.eye_x, f.eye_height, f.eye_z) * std::min(dist, double(g.haze));
    return std::exp(-double(g.density) * f.ground_strength * std::max(depth, haze));
}

struct GroundError {
    double mean = 0.0, worst = 0.0;
};

GroundError ground_error(const Country& country, double x, double y, double z) {
    matm_fog_map* map = matm_fog_map_create(kCells, kCell);
    fill(map, country, int64_t(std::floor(x / kCell)) - kCells / 2, int64_t(std::floor(z / kCell)) - kCells / 2, false);
    matm_fog_settings s = ground_settings();
    matm_fog_frame f = ground_frame(x, y, z);
    GroundError e;
    int n = 0;
    for (int yaw = 0; yaw < 360; yaw += 15) {
        for (double pitch : {-70.0, -35.0, -15.0, -8.0, -3.0, -1.0, 0.0, 2.0, 10.0, 60.0}) {
            for (double dist : {6.0, 20.0, 60.0, 200.0, 1e9}) {
                double a = yaw * 0.0174532925, b = pitch * 0.0174532925;
                const float dir[3] = {float(std::cos(a) * std::cos(b)), float(std::sin(b)), float(std::sin(a) * std::cos(b))};
                float t = -1.0f, light[3];
                CHECK(matm_fog_ground_eval(&s, &f, map, dir, float(dist), &t, light) == MATM_OK);
                CHECK_NEAR(light[2], 0.12 * (1.0 - t), 1e-6);
                double off = std::fabs(t - marched(country, s, f, dir, dist));
                e.mean += off;
                e.worst = std::max(e.worst, off);
                n++;
            }
        }
    }
    e.mean /= n;
    matm_fog_map_destroy(map);
    return e;
}

// The few map samples of the model against a fine march, from in the fog, over it and beside it.
void test_ground_fog_depth() {
    Country hills;
    Country plain;
    plain.relief = 0.0;
    struct {
        const char* what;
        const Country* country;
        double x, y, z, mean, worst;
    } cases[] = {
        {"standing in it", &hills, 20.0, 82.0, -40.0, 0.001, 0.05},
        {"over it", &hills, 20.0, 125.0, -40.0, 0.003, 0.2},
        {"beside it", &hills, 300.0, 98.0, -40.0, 0.003, 0.15},
        {"on a plain", &plain, 20.0, 82.0, -40.0, 0.0005, 0.01},
    };
    for (const auto& c : cases) {
        GroundError e = ground_error(*c.country, c.x, c.y, c.z);
        std::printf("ground fog, %s: transmittance off by %.4f on average, %.4f at worst\n", c.what, e.mean, e.worst);
        CHECK(e.mean < c.mean);
        CHECK(e.worst < c.worst);
    }
}

void test_ground_fog_map() {
    Country country;
    matm_fog_map* map = matm_fog_map_create(kCells, kCell);
    CHECK(map != nullptr);
    matm_fog_settings s = ground_settings();
    float block[MATM_FOG_BLOCK_FLOATS];
    matm_fog_frame f = ground_frame(20.0, 82.0, -40.0);
    CHECK(matm_fog_block(&s, &f, map, block) == MATM_OK);
    CHECK(block[63] == 0.0f);  // nothing in it yet
    int32_t cells = 0;
    CHECK(fill(map, country, -62, -69, false, &cells) == 1);
    CHECK(cells == kCells * kCells);
    CHECK(fill(map, country, -62, -69, false) == 0);  // where it is already

    // The same cells reached in steps, in any direction, or all at once: the same fog.
    int32_t moved = 0;
    CHECK(fill(map, country, -58, -69, false, &moved) == 1);
    CHECK(moved == 4 * kCells);
    CHECK(fill(map, country, -61, -73, false, &moved) == 2);
    matm_fog_map* whole = matm_fog_map_create(kCells, kCell);
    fill(whole, country, -61, -73, false);
    float once[MATM_FOG_BLOCK_FLOATS];
    CHECK(matm_fog_block(&s, &f, map, block) == MATM_OK);
    CHECK(matm_fog_block(&s, &f, whole, once) == MATM_OK);
    CHECK(block[63] == 0.08f);
    for (int i = 0; i < MATM_FOG_BLOCK_FLOATS; i++) {
        if (i != 75) CHECK(block[i] == once[i]);  // 75 counts from the map's own base
    }
    const float dir[3] = {0.8f, -0.1f, 0.59f};
    float t1 = 0.0f, t2 = 0.0f, light[3];
    CHECK(matm_fog_ground_eval(&s, &f, map, dir, 90.0f, &t1, light) == MATM_OK);
    CHECK(matm_fog_ground_eval(&s, &f, whole, dir, 90.0f, &t2, light) == MATM_OK);
    CHECK(t1 == t2 && t1 < 0.3f);
    matm_fog_map_destroy(whole);

    // The box holds the fog: from the wood's edge to the reach.
    float reach = MATM_FOG_MAP_REACH * kCells * kCell;
    CHECK(block[64] <= 30.0f - 220.0f - 20.0f - 20.0f && block[64] >= -reach);
    CHECK(block[68] >= 30.0f + 220.0f - 20.0f && block[68] <= reach);
    CHECK(block[76] > 0.5f && block[76] <= 1.0f);  // the eye stands in it
    // Out of the wood's reach, or with no strength, there is none.
    matm_fog_frame off = f;
    off.ground_strength = 0.0f;
    CHECK(matm_fog_block(&s, &off, map, block) == MATM_OK);
    CHECK(block[63] == 0.0f);
    CHECK(matm_fog_ground_eval(&s, &off, map, dir, 90.0f, &t1, light) == MATM_OK);
    CHECK(t1 == 1.0f && light[0] == 0.0f);
    CHECK(matm_fog_ground_eval(&s, &f, nullptr, dir, 90.0f, &t1, light) == MATM_OK);
    CHECK(t1 == 1.0f);

    // A cave under the wood is clear, and so is the sky over it.
    matm_fog_frame cave = ground_frame(20.0, 40.0, -40.0);
    const float along[3] = {1.0f, 0.0f, 0.0f};
    CHECK(matm_fog_ground_eval(&s, &cave, map, along, 1e9f, &t1, light) == MATM_OK);
    CHECK(t1 == 1.0f);
    // From inside, straight up shows the haze.
    const float up[3] = {0.0f, 1.0f, 0.0f};
    CHECK(matm_fog_ground_eval(&s, &f, map, up, 1e9f, &t1, light) == MATM_OK);
    CHECK(t1 < std::exp(-0.08f * 24.0f * 0.5f) && t1 >= std::exp(-0.08f * 24.0f) - 1e-4f);

    // Far from the origin the same country gives the same fog.
    const int64_t shift = int64_t{1} << 28;  // cells
    matm_fog_map* far_map = matm_fog_map_create(kCells, kCell);
    matm_fog_map_fill out[MATM_FOG_MAP_FILLS];
    CHECK(matm_fog_map_move(far_map, shift - 61, -73, 0, out) == 1);
    float* to = out[0].data;
    for (int64_t cz = -73; cz < -73 + kCells; cz++) {
        for (int64_t cx = -61; cx < -61 + kCells; cx++) {
            *to++ = country.coverage(cx, cz);
            *to++ = country.height(cx, cz);
        }
    }
    CHECK(matm_fog_map_commit(far_map) == MATM_OK);
    matm_fog_frame far_frame = f;
    far_frame.eye_x += double(shift) * kCell;
    CHECK(matm_fog_ground_eval(&s, &f, map, dir, 90.0f, &t1, light) == MATM_OK);
    CHECK(matm_fog_ground_eval(&s, &far_frame, far_map, dir, 90.0f, &t2, light) == MATM_OK);
    CHECK_NEAR(t1, t2, 1e-6);
    matm_fog_map_destroy(far_map);

    // Refused cells leave the map as it was, and a map can be moved again after.
    CHECK(matm_fog_map_move(map, -50, -73, 0, out) == 1);
    out[0].data[0] = 1.5f;
    CHECK(matm_fog_map_commit(map) == MATM_ERR_ARG);
    CHECK(error_mentions("coverage"));
    CHECK(matm_fog_ground_eval(&s, &f, map, dir, 90.0f, &t2, light) == MATM_OK);
    CHECK(t1 == t2);
    CHECK(matm_fog_map_commit(map) == MATM_OK);  // nothing handed out: nothing to do
    // Another world.
    Country bare;
    bare.radius = -100.0;
    CHECK(fill(map, bare, -61, -73, true) == 1);
    CHECK(matm_fog_block(&s, &f, map, block) == MATM_OK);
    CHECK(block[63] == 0.0f);
    matm_fog_map_destroy(map);

    CHECK(matm_fog_map_create(2, 8.0f) == nullptr);
    CHECK(matm_fog_map_create(64, 0.0f) == nullptr);
    CHECK(error_mentions("cell_size"));
    CHECK(matm_fog_map_move(nullptr, 0, 0, 0, out) == MATM_ERR_ARG);
    CHECK(matm_fog_map_commit(nullptr) == MATM_ERR_ARG);
    matm_fog_map_destroy(nullptr);
    matm_fog_settings bad = s;
    bad.ground.depth = 0.0f;
    CHECK(matm_fog_block(&bad, &f, nullptr, block) == MATM_ERR_ARG);
    matm_fog_frame bad_f = f;
    bad_f.ground_strength = -1.0f;
    CHECK(matm_fog_block(&s, &bad_f, nullptr, block) == MATM_ERR_ARG);
    CHECK(error_mentions("ground_strength"));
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
    CHECK(glsl.find("const vec3 AUREOLE_TINT = vec3(1.0, 0.8, 0.5);") != std::string::npos);
    CHECK(glsl.find("const float AUREOLE_STRENGTH = 0.4;") != std::string::npos);
    CHECK(glsl.find("const float AUREOLE_WIDTH = 0.25;") != std::string::npos);
    CHECK(glsl.find("const float SUN_SINK = 0.12;") != std::string::npos);
    // ... and the block the shader declares has the rows the packer writes, in order.
    std::ifstream fog_in(MASON_SHADER_ROOT "/atmosphere/fog.glsl");
    CHECK(fog_in.good());
    std::stringstream fog_text;
    fog_text << fog_in.rdbuf();
    std::string fog = fog_text.str();
    const char* rows[] = {"mfEye", "mfDistance", "mfColor", "mfLayerA", "mfLayerB", "mfLayerLimit", "mfHazeTint",
                          "mfSun", "mfSunFlat", "mfSunsetGold", "mfEarthShadow", "mfAureole", "mfMedium", "mfSkyVeil",
                          "mfMediumDepth", "mfGround", "mfGroundLow", "mfGroundHigh", "mfGroundMap", "mfGroundEye"};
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
    // ... and the ground fog's constants.
    CHECK(fog.find("const int GROUND_STEPS = 10;") != std::string::npos);
    CHECK(fog.find("const float GROUND_OPAQUE = 6.0;") != std::string::npos);
    CHECK(fog.find("const float GROUND_FULL_REACH = 0.75;") != std::string::npos);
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
    test_sky_errors();
    test_sky_veil();
    test_sunset_weight();
    test_fog_layers();
    test_fog_eval();
    test_fog_block_and_errors();
    test_ground_fog_map();
    test_ground_fog_depth();
    test_glsl_mirror();
    if (failures != 0) {
        std::fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    std::printf("atmosphere: ok\n");
    return 0;
}
