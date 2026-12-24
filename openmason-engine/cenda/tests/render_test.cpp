// Cenda render (cx_*): what runs without a GL context. The handshake, the Earth's atmosphere
// settings, the error paths of every entry point before GL is loaded, and GL loading itself
// against a fake proc-address function (a missing entry point is named and nothing is loaded;
// a complete table loads). The passes themselves need a context: the engine's opt-in GL test
// AtmosphereNativeParityGlTest (-Dopenmason.sky.gl=true) proves them texel for texel against
// the Java passes they replaced. Plain CHECKs.

#include "cenda/render.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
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

bool error_mentions(const char* text) { return std::strstr(cx_last_error(), text) != nullptr; }

void dummy_gl_function() {}

const char* g_withheld = nullptr;  // the one entry point the fake lacks (nullptr = none)

cx_gl_proc fake_get_proc(const char* name) {
    if (g_withheld != nullptr && std::strcmp(name, g_withheld) == 0) return nullptr;
    return &dummy_gl_function;
}

cx_gl_proc empty_get_proc(const char*) { return nullptr; }

void test_handshake() { CHECK(cx_abi_version() == CX_ABI_VERSION); }

void test_earth() {
    cx_atmosphere_settings s{};
    CHECK(cx_atmosphere_settings_earth(&s) == CX_OK);
    CHECK(s.bottom_radius == 6360.0f);
    CHECK(s.top_radius == 6460.0f);
    CHECK(s.rayleigh_scattering[0] == 5.802e-3f);
    CHECK(s.rayleigh_scattering[1] == 13.558e-3f);
    CHECK(s.rayleigh_scattering[2] == 33.1e-3f);
    CHECK(s.rayleigh_scale_height == 8.0f);
    for (int i = 0; i < 3; i++) {
        CHECK(s.mie_scattering[i] == 3.996e-3f);
        CHECK(s.mie_absorption[i] == 4.4e-3f);
        CHECK(s.ground_albedo[i] == 0.3f);
    }
    CHECK(s.mie_scale_height == 1.2f);
    CHECK(s.mie_g == 0.8f);
    CHECK(s.ozone_absorption[0] == 0.650e-3f);
    CHECK(s.ozone_absorption[1] == 1.881e-3f);
    CHECK(s.ozone_absorption[2] == 0.085e-3f);
    CHECK(s.ozone_center == 25.0f);
    CHECK(s.ozone_width == 30.0f);
    CHECK(cx_atmosphere_settings_earth(nullptr) == CX_ERR_ARG);
}

void test_without_gl() {
    CHECK(cx_gl_loaded() == 0);
    const char* src = "#version 330 core\nvoid main() {}\n";
    CHECK(cx_atmosphere_create(src, src, src, src) == nullptr);
    CHECK(error_mentions("cx_gl_load"));
    CHECK(cx_atmosphere_create(nullptr, src, src, src) == nullptr);
    CHECK(error_mentions("missing"));
    CHECK(cx_tonemap_create(src, src) == nullptr);
    CHECK(error_mentions("cx_gl_load"));
    CHECK(cx_tonemap_create(src, nullptr) == nullptr);

    CHECK(cx_atmosphere_update(nullptr, 0.5f, -0.5f, 0.0f) == CX_ERR_ARG);
    CHECK(cx_atmosphere_bind(nullptr, 1, 1) == CX_ERR_ARG);
    CHECK(cx_atmosphere_unbind(nullptr) == CX_ERR_ARG);
    cx_atmosphere_settings s{};
    cx_atmosphere_settings_earth(&s);
    CHECK(cx_atmosphere_set_settings(nullptr, &s) == CX_ERR_ARG);
    CHECK(cx_atmosphere_get_settings(nullptr, &s) == CX_ERR_ARG);
    uint32_t textures[4] = {};
    CHECK(cx_atmosphere_textures(nullptr, textures) == CX_ERR_ARG);
    CHECK(cx_atmosphere_view_height(nullptr) == 0.0f);
    CHECK(cx_tonemap_draw(nullptr, 1, 1.0f, 0.0f) == CX_ERR_ARG);
    cx_atmosphere_destroy(nullptr);
    cx_tonemap_destroy(nullptr);
}

// The water pass's GL-free half: the default look, settings validation, and the wave lattice.
void test_water_settings() {
    cx_water_settings s{};
    CHECK(cx_water_settings_default(&s) == CX_OK);
    CHECK(cx_water_settings_default(nullptr) == CX_ERR_ARG);
    CHECK(s.wave_count == 5);
    CHECK(s.ior == 1.333f);
    CHECK(s.pattern_period == 4096.0f);
    CHECK(s.ssr_steps == 24);
    float total = 0.0f;
    for (int i = 0; i < s.wave_count; i++) {
        // Unit directions, so wavenumber alone is the spatial frequency.
        float len = std::sqrt(s.waves[i].dir_x * s.waves[i].dir_x + s.waves[i].dir_z * s.waves[i].dir_z);
        CHECK(std::fabs(len - 1.0f) < 2e-3f);
        total += s.waves[i].amplitude;
    }
    // The voxel vertex stage clamps a cell's surface to +-0.18 blocks: the waves stay inside it.
    CHECK(total <= 0.18f);
    // Red is absorbed first: what makes thick water blue.
    CHECK(s.absorption[0] > s.absorption[1] && s.absorption[1] > s.absorption[2]);
}

double wrap_pi(double v) {
    const double two_pi = 6.283185307179586;
    v = std::fmod(v, two_pi);
    if (v > 3.141592653589793) v -= two_pi;
    if (v < -3.141592653589793) v += two_pi;
    return v;
}

void test_water_waves() {
    cx_water_settings s{};
    cx_water_settings_default(&s);
    float phases[CX_WATER_MAX_WAVES];
    CHECK(cx_water_wave_phases(nullptr, 0, 0, phases) == CX_ERR_ARG);
    CHECK(cx_water_wave_phases(&s, 0, 0, nullptr) == CX_ERR_ARG);
    CHECK(cx_water_wave_phases(&s, 0, 0, phases) == CX_OK);
    for (float p : phases) CHECK(p == 0.0f);

    // A world point's wave argument must not depend on which origin it is measured from: the
    // origin's phase plus the render-space offset is the same angle for two origins 512 blocks
    // apart, near zero and at +-2^40 blocks.
    const int64_t origins[] = {0, 4096, -8192, (int64_t{1} << 40) + 512, -(int64_t{1} << 40) - 1024};
    for (int64_t base : origins) {
        float a[CX_WATER_MAX_WAVES];
        float b[CX_WATER_MAX_WAVES];
        CHECK(cx_water_wave_phases(&s, base, -base, a) == CX_OK);
        CHECK(cx_water_wave_phases(&s, base + 512, -base + 256, b) == CX_OK);
        for (int i = 0; i < s.wave_count; i++) {
            CHECK(a[i] >= 0.0f && a[i] < 6.2832f);
            const cx_water_wave& w = s.waves[i];
            // The point at render (600, -300) from the first origin is (88, -556) from the second.
            double from_a = a[i] + (600.0 * w.dir_x + -300.0 * w.dir_z) * w.wavenumber;
            double from_b = b[i] + (88.0 * w.dir_x + -556.0 * w.dir_z) * w.wavenumber;
            CHECK(std::fabs(wrap_pi(from_a - from_b)) < 2e-3);
        }
        for (int i = s.wave_count; i < CX_WATER_MAX_WAVES; i++) CHECK(a[i] == 0.0f);
    }

    // The height mirror: the sum the vertex stage evaluates, bounded by the amplitudes.
    CHECK(cx_water_wave_height(nullptr, 1.0, 2.0, 3.0f) == 0.0f);
    float bound = 0.0f;
    for (int i = 0; i < s.wave_count; i++) bound += s.waves[i].amplitude;
    float lo = 1.0f, hi = -1.0f;
    for (int i = 0; i < 400; i++) {
        float h = cx_water_wave_height(&s, i * 0.37 - 20.0, i * 0.91 + 5.0, static_cast<float>(i) * 0.05f);
        CHECK(std::fabs(h) <= bound + 1e-5f);
        lo = std::fmin(lo, h);
        hi = std::fmax(hi, h);
    }
    CHECK(hi > 0.03f && lo < -0.03f);  // it does move
    // One wave alone is a plain sine.
    cx_water_settings one{};
    cx_water_settings_default(&one);
    one.wave_count = 1;
    const cx_water_wave& w = one.waves[0];
    double arg = (3.0 * w.dir_x + 4.0 * w.dir_z) * w.wavenumber + 2.0 * w.speed;
    CHECK(std::fabs(cx_water_wave_height(&one, 3.0, 4.0, 2.0f) - w.amplitude * std::sin(arg)) < 1e-5);
    // Far from zero the lattice is still the same function (period 2 pi / k along the wave).
    double period = 6.283185307179586 / w.wavenumber;
    double far_x = 3.0 + w.dir_x * period * 1.0e6;
    double far_z = 4.0 + w.dir_z * period * 1.0e6;
    CHECK(std::fabs(cx_water_wave_height(&one, far_x, far_z, 2.0f) - cx_water_wave_height(&one, 3.0, 4.0, 2.0f))
          < 1e-3);
    one.wave_count = CX_WATER_MAX_WAVES + 1;
    CHECK(cx_water_wave_height(&one, 3.0, 4.0, 2.0f) == 0.0f);
    CHECK(cx_water_wave_phases(&one, 0, 0, phases) == CX_ERR_ARG);
}

void test_water_without_gl() {
    CHECK(cx_water_create() == nullptr);
    CHECK(error_mentions("cx_gl_load"));
    cx_water_settings s{};
    cx_water_settings_default(&s);
    cx_water_frame f{};
    CHECK(cx_water_set_settings(nullptr, &s) == CX_ERR_ARG);
    CHECK(cx_water_get_settings(nullptr, &s) == CX_ERR_ARG);
    CHECK(cx_water_begin(nullptr, 1, &f) == CX_ERR_ARG);
    CHECK(cx_water_stage(nullptr, CX_WATER_STAGE_COLOR) == CX_ERR_ARG);
    CHECK(cx_water_fade(nullptr, 1.0f) == CX_ERR_ARG);
    CHECK(cx_water_end(nullptr) == CX_ERR_ARG);
    uint32_t textures[2] = {};
    CHECK(cx_water_textures(nullptr, textures) == CX_ERR_ARG);
    cx_water_destroy(nullptr);
    // The frame is plain data with no padding the binding could get wrong.
    CHECK(sizeof(cx_water_frame) == 272);
    CHECK(sizeof(cx_water_wave) == 20);
    CHECK(sizeof(cx_water_settings) == 4 + 8 * 20 + 29 * 4);
}

// The underwater pass's GL-free half: the closed-form fog against a numeric march of the same
// model, and its limits.
void test_underwater_fog() {
    cx_underwater_settings s{};
    CHECK(cx_underwater_settings_default(&s) == CX_OK);
    CHECK(cx_underwater_settings_default(nullptr) == CX_ERR_ARG);
    CHECK(s.extinction[0] > s.extinction[1] && s.extinction[1] > s.extinction[2]);
    CHECK(sizeof(cx_underwater_settings) == 17 * 4);
    CHECK(sizeof(cx_underwater_frame) == 208);

    float t[3], in[3];
    CHECK(cx_underwater_fog(nullptr, 1.0f, 0.0f, 1.0f, t, in) == CX_ERR_ARG);
    CHECK(cx_underwater_fog(&s, 1.0f, 0.0f, 1.0f, nullptr, in) == CX_ERR_ARG);
    // Nothing crossed: everything arrives, nothing is added.
    CHECK(cx_underwater_fog(&s, 5.0f, 0.3f, 0.0f, t, in) == CX_OK);
    for (int c = 0; c < 3; c++) CHECK(t[c] == 1.0f && in[c] == 0.0f);

    const float cases[][3] = {{0.0f, 0.0f, 500.0f}, {6.0f, -0.7f, 30.0f},  {6.0f, 0.5f, 100.0f},
                              {20.0f, 1.0f, 8.0f},  {40.0f, -1.0f, 15.0f}, {3.0f, 0.02f, 60.0f}};
    for (const auto& k : cases) {
        float depth = k[0], dy = k[1], dist = k[2];
        CHECK(cx_underwater_fog(&s, depth, dy, dist, t, in) == CX_OK);
        double path = dist;
        if (dy > 1e-6) path = std::fmin(path, static_cast<double>(depth) / dy);
        for (int c = 0; c < 3; c++) {
            double sigma = s.extinction[c];
            CHECK(std::fabs(t[c] - std::exp(-sigma * path)) < 1e-5);
            // Midpoint rule over the same model.
            const int n = 20000;
            double sum = 0.0;
            for (int i = 0; i < n; i++) {
                double at = path * (i + 0.5) / n;
                double z = std::fmax(depth - dy * at, 0.0);
                double light = s.min_light + (1.0 - s.min_light) * std::exp(-s.depth_falloff * z);
                sum += sigma * light * std::exp(-sigma * at);
            }
            sum *= path / n;
            CHECK(std::fabs(in[c] - sum) < 2e-4);
        }
    }
    // A long level look just under the surface scatters the whole scatter colour back.
    CHECK(cx_underwater_fog(&s, 0.0f, 0.0f, 4000.0f, t, in) == CX_OK);
    for (int c = 0; c < 3; c++) CHECK(std::fabs(in[c] - 1.0f) < 1e-3 && t[c] < 1e-6f);
    // Brighter looking up than down, darker the deeper the eye.
    float up[3], down[3], deep[3];
    cx_underwater_fog(&s, 10.0f, 0.6f, 50.0f, t, up);
    cx_underwater_fog(&s, 10.0f, -0.6f, 50.0f, t, down);
    cx_underwater_fog(&s, 40.0f, -0.6f, 50.0f, t, deep);
    CHECK(up[2] > down[2]);
    CHECK(deep[2] < down[2]);
    // It builds up gradually: no step in the first blocks.
    float near1[3], near2[3];
    cx_underwater_fog(&s, 5.0f, 0.0f, 1.0f, t, near1);
    cx_underwater_fog(&s, 5.0f, 0.0f, 2.0f, t, near2);
    CHECK(near1[2] < 0.05f && near2[2] > near1[2] && near2[2] < 2.1f * near1[2]);

    cx_underwater_settings bad = s;
    bad.shaft_steps = 33;
    CHECK(cx_underwater_fog(&bad, 1.0f, 0.0f, 1.0f, t, in) == CX_ERR_ARG);
    CHECK(cx_underwater_set_settings(nullptr, &s) == CX_ERR_ARG);
    CHECK(cx_underwater_get_settings(nullptr, &s) == CX_ERR_ARG);
    cx_underwater_frame f{};
    CHECK(cx_underwater_draw(nullptr, &f) == CX_ERR_ARG);
    CHECK(cx_underwater_draw_with(nullptr, 7, &f) == CX_ERR_ARG);
    const char* src = "#version 330 core\nvoid main() {}\n";
    CHECK(cx_underwater_create(src, src) == nullptr);
    CHECK(error_mentions("cx_gl_load"));
    CHECK(cx_underwater_create(nullptr, src) == nullptr);
    cx_underwater_destroy(nullptr);
}

void test_loading() {
    CHECK(cx_gl_load(nullptr) == CX_ERR_ARG);
    CHECK(cx_gl_loaded() == 0);

    CHECK(cx_gl_load(&empty_get_proc) == CX_ERR_GL);
    CHECK(error_mentions("glGetIntegerv"));
    CHECK(cx_gl_loaded() == 0);

    g_withheld = "glDrawArrays";
    CHECK(cx_gl_load(&fake_get_proc) == CX_ERR_GL);
    CHECK(error_mentions("glDrawArrays"));
    CHECK(cx_gl_loaded() == 0);

    // A complete table loads. Nothing may call into it afterwards: the functions are fakes.
    g_withheld = nullptr;
    CHECK(cx_gl_load(&fake_get_proc) == CX_OK);
    CHECK(std::string(cx_last_error()).empty());
    CHECK(cx_gl_loaded() == 1);
}

}  // namespace

// The volumetrics pass's GL-free half (OpenMason #112): the default settings, the struct
// layouts the Java binding mirrors, and every entry point's error path before GL is loaded.
void test_volume_without_gl() {
    // com.openmason.engine.rendering.volume.{VolumeSettings,VolumeFrame} and CendaRender.createVolume.
    static_assert(sizeof(cx_volume_settings) == 128, "VolumeSettings.BYTES");
    static_assert(sizeof(cx_volume_frame) == 256, "VolumeFrame.BYTES");
    static_assert(sizeof(void*) != 8 || sizeof(cx_volume_sources) == 104, "CendaRender.createVolume");

    cx_volume_settings s{};
    CHECK(cx_volume_settings_default(&s) == CX_OK);
    CHECK(cx_volume_settings_default(nullptr) == CX_ERR_ARG);
    CHECK(s.cascade_count == 2);
    CHECK(s.light_texel[1] > s.light_texel[0]);
    CHECK(s.divisor == 2 && s.max_steps == 256 && s.interleave == 1);
    CHECK(s.history_weight == 0.9f);

    const char* vert = "#version 330 core\nvoid main() {}\n";
    const char* stage = "#version 330 core\n// @volume-defines\n// @volume-module\nvoid main() {}\n";
    const char* entry_stage = "#version 330 core\n// @volume-entry\nvoid main() {}\n";
    cx_volume_sources src{};
    src.fullscreen_vert = vert;
    src.march_frag = stage;
    src.light_frag = stage;
    src.temporal_frag = entry_stage;
    src.composite_frag = entry_stage;
    src.module = "float m;\n";
    src.entry_module = "float e;\n";
    src.variant_count = 1;
    CHECK(cx_volume_create(nullptr) == nullptr);
    // Complete sources, no context: the error is GL's, not the sources'.
    CHECK(cx_volume_create(&src) == nullptr);
    CHECK(error_mentions("cx_gl_load"));
    // A missing marker is reported with or without a context.
    src.march_frag = "#version 330 core\nvoid main() {}\n";
    CHECK(cx_volume_create(&src) == nullptr);
    CHECK(error_mentions("@volume-module"));
    src.march_frag = stage;
    src.temporal_frag = vert;
    CHECK(cx_volume_create(&src) == nullptr);
    CHECK(error_mentions("@volume-entry"));
    src.temporal_frag = entry_stage;
    src.variant_count = 0;
    CHECK(cx_volume_create(&src) == nullptr);
    src.variant_count = CX_VOLUME_MAX_VARIANTS + 1;
    CHECK(cx_volume_create(&src) == nullptr);
    src.variant_count = 1;
    src.module = nullptr;
    CHECK(cx_volume_create(&src) == nullptr);
    CHECK(error_mentions("missing"));

    cx_volume_frame frame{};
    uint32_t names[8] = {};
    CHECK(cx_volume_set_settings(nullptr, &s) == CX_ERR_ARG);
    CHECK(cx_volume_get_settings(nullptr, &s) == CX_ERR_ARG);
    CHECK(cx_volume_programs(nullptr, names, 8) == CX_ERR_ARG);
    CHECK(cx_volume_render(nullptr, &frame) == CX_ERR_ARG);
    const int64_t origin[3] = {0, 0, 0};
    CHECK(cx_volume_light_bind(nullptr, 1, 0, origin) == CX_ERR_ARG);
    CHECK(cx_volume_textures(nullptr, names) == CX_ERR_ARG);
    CHECK(cx_volume_gpu_bytes(nullptr) == 0);
    CHECK(cx_volume_last_bake(nullptr) == 0);
    float ms[4] = {};
    CHECK(cx_volume_profile(nullptr, 1) == CX_ERR_ARG);
    CHECK(cx_volume_timings(nullptr, ms) == CX_ERR_ARG);
    cx_volume_destroy(nullptr);
}
// The post stack (OpenMason #127): defaults (every effect off), clamping, argument errors and
// what runs before GL is loaded.
void test_post_without_gl() {
    CHECK(cx_post_defaults(nullptr) == CX_ERR_ARG);
    cx_post_settings d{};
    CHECK(cx_post_defaults(&d) == CX_OK);
    CHECK(sizeof(cx_post_settings) == 34 * 4);
    CHECK(sizeof(cx_post_frame) == 156);
    CHECK(sizeof(cx_post_sources) == 15 * sizeof(void*));
    CHECK(d.tonemapper == CX_TONEMAPPER_ACES);
    CHECK(d.grade == 0);
    CHECK(d.bloom == 0);
    CHECK(d.ao == 0);
    CHECK(d.aa == CX_AA_NONE);
    for (int i = 0; i < 3; i++) {
        CHECK(d.lift[i] == 0.0f);
        CHECK(d.gamma[i] == 1.0f);
        CHECK(d.gain[i] == 1.0f);
    }
    CHECK(d.saturation == 1.0f);
    CHECK(d.bloom_threshold == 1.0f);
    CHECK(d.bloom_intensity == 0.05f);
    CHECK(d.ao_radius == 1.0f);
    CHECK(d.ao_fade_end > d.ao_fade_start);
    CHECK(d.fxaa_subpixel == 0.75f);
    CHECK(d.taa_feedback == 0.9f);
    CHECK(d.taa_near == 0.0f);

    cx_post_sources src{};
    CHECK(cx_post_create(nullptr) == nullptr);
    CHECK(error_mentions("missing"));
    CHECK(cx_post_create(&src) == nullptr);
    const char* text = "void main() {}";
    src = cx_post_sources{text, text, text, text, text, text, text, text, text, text, text, text, text, text, text};
    CHECK(cx_post_create(&src) == nullptr);  // no GL yet
    CHECK(error_mentions("GL"));

    CHECK(cx_post_set_settings(nullptr, &d) == CX_ERR_ARG);
    CHECK(cx_post_get_settings(nullptr, &d) == CX_ERR_ARG);
    CHECK(cx_post_set_lut(nullptr, nullptr, 0) == CX_ERR_ARG);
    CHECK(cx_post_ambient_attach(nullptr, 1, 4, 4) == CX_ERR_ARG);
    CHECK(cx_post_begin_frame(nullptr, 1) == CX_ERR_ARG);
    CHECK(cx_post_ambient_capture(nullptr, 1, 1) == CX_ERR_ARG);
    CHECK(cx_post_ambient_occlusion(nullptr, nullptr) == CX_ERR_ARG);
    CHECK(cx_post_finish(nullptr, nullptr) == CX_ERR_ARG);
    CHECK(cx_post_texture(nullptr, CX_POST_TEXTURE_AO) == 0);
    float jitter[2] = {1.0f, 1.0f};
    CHECK(cx_post_jitter(nullptr, 4, 4, jitter) == CX_ERR_ARG);
    cx_post_destroy(nullptr);

    // God rays: argument errors, and nothing before GL.
    CHECK(cx_godrays_create(nullptr, text, text) == nullptr);
    CHECK(cx_godrays_create(text, text, text) == nullptr);
    CHECK(error_mentions("GL"));
    cx_godrays_frame gf{};
    CHECK(cx_godrays_apply(nullptr, &gf) == CX_ERR_ARG);
    CHECK(cx_godrays_drew(nullptr) == 0);
    cx_godrays_destroy(nullptr);
}

int main() {
    test_handshake();
    test_earth();
    test_without_gl();
    test_water_settings();
    test_water_waves();
    test_water_without_gl();
    test_underwater_fog();
    test_volume_without_gl();
    test_post_without_gl();
    test_loading();
    if (failures != 0) {
        std::fprintf(stderr, "render: %d check(s) failed\n", failures);
        return 1;
    }
    std::printf("render: ok\n");
    return 0;
}
