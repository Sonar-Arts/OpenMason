// Cenda render (cx_*): what runs without a GL context. The handshake, the Earth's atmosphere
// settings, the error paths of every entry point before GL is loaded, and GL loading itself
// against a fake proc-address function (a missing entry point is named and nothing is loaded;
// a complete table loads). The passes themselves need a context: the engine's opt-in GL test
// AtmosphereNativeParityGlTest (-Dopenmason.sky.gl=true) proves them texel for texel against
// the Java passes they replaced. Plain CHECKs.

#include "cenda/render.h"

#include <cstdio>
#include <cstring>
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

int main() {
    test_handshake();
    test_earth();
    test_without_gl();
    test_loading();
    if (failures != 0) {
        std::fprintf(stderr, "render: %d check(s) failed\n", failures);
        return 1;
    }
    std::printf("render: ok\n");
    return 0;
}
