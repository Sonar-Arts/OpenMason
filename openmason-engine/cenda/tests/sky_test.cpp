// Mason sky (msk_*, OpenMason #219) over a fake GL, with the engine's own shaders: every uniform the pass sets is declared by
// them and gets the right part of the sky state, the dome is drawn at the far plane without writing depth, and the host's
// state comes back. What it looks like was compared with the Java renderer it replaced, bit for bit. Plain CHECKs.

#include "cenda/render.h"
#include "mason/gl_state.h"
#include "mason/program.h"
#include "mason/sky.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <map>
#include <regex>
#include <string>
#include <vector>

#if defined(_WIN32) && !defined(_WIN64)
#define FAKE_GLAPI __stdcall
#else
#define FAKE_GLAPI
#endif

namespace {

int failures = 0;

#define CHECK(cond)                                                                       \
    do {                                                                                  \
        if (!(cond)) {                                                                    \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                                   \
        }                                                                                 \
    } while (0)

std::string file(const std::string& path) {
    std::ifstream in(std::string(MASON_RESOURCES) + path, std::ios::binary);
    CHECK(in.good());
    return {std::istreambuf_iterator<char>(in), {}};
}

std::string shader(const char* path) {
    mpr_source* s = mpr_source_create(path);
    while (const char* wanted = mpr_source_wants(s)) {
        const std::string at = wanted;
        const std::string text = file(at);
        mpr_source_give(s, at.c_str(), text.data(), static_cast<int64_t>(text.size()));
    }
    const char* text = mpr_source_text(s, nullptr, nullptr);
    CHECK(text != nullptr);
    std::string out = text != nullptr ? text : "";
    mpr_source_destroy(s);
    return out;
}

// ---- the fake GL ------------------------------------------------------------------------------------------------------

struct Fake {
    std::map<unsigned, std::string> shaders, programs;  // a program's stages, one after the other
    std::map<int, std::string> names;                   // of uniform locations: "program/name"
    std::map<std::string, std::vector<float>> values;
    std::map<unsigned, bool> on;
    std::map<int, unsigned> textures;  // 2D, by unit
    unsigned next = 1, program = 0, array = 0;
    int unit = 0, depth_func = 0x0204, draws = 0;  // GL_GREATER
    unsigned char depth_writes = 1;
    // Of the dome's draw.
    std::map<std::string, std::vector<float>> drawn;
    std::map<int, unsigned> drawn_textures;
} fake;

unsigned FAKE_GLAPI fk_create(unsigned) { return fake.next++; }
unsigned FAKE_GLAPI fk_create_program() { return fake.next++; }
void FAKE_GLAPI fk_source(unsigned id, int, const char* const* text, const int* size) {
    fake.shaders[id] = std::string(*text, static_cast<size_t>(*size));
}
void FAKE_GLAPI fk_attach(unsigned program, unsigned shader) { fake.programs[program] += fake.shaders[shader]; }
void FAKE_GLAPI fk_ok(unsigned, unsigned, int* out) { *out = 1; }
int FAKE_GLAPI fk_location(unsigned program, const char* name) {
    if (!std::regex_search(fake.programs[program], std::regex("uniform\\s+\\w+\\s+" + std::string(name) + "\\s*;"))) return -1;
    const std::string key = std::to_string(program) + "/" + name;
    for (const auto& [at, known] : fake.names) {
        if (known == key) return at;
    }
    const int at = static_cast<int>(fake.names.size()) + 10;
    fake.names[at] = key;
    return at;
}
void set(int at, std::initializer_list<float> v) {
    const std::string& key = fake.names[at];
    CHECK(key.starts_with(std::to_string(fake.program) + "/"));  // the program in use is the one that has it
    fake.values[key.substr(key.find('/') + 1)] = v;
}
void FAKE_GLAPI fk_1i(int at, int v) { set(at, {static_cast<float>(v)}); }
void FAKE_GLAPI fk_1f(int at, float v) { set(at, {v}); }
void FAKE_GLAPI fk_3f(int at, float a, float b, float c) { set(at, {a, b, c}); }
void FAKE_GLAPI fk_m4(int at, int, unsigned char, const float* m) { set(at, {m[0], m[5], m[15]}); }
void FAKE_GLAPI fk_gen(int n, unsigned* out) {
    for (int i = 0; i < n; i++) out[i] = fake.next++;
}
void FAKE_GLAPI fk_enable(unsigned what) { fake.on[what] = true; }
void FAKE_GLAPI fk_disable(unsigned what) { fake.on[what] = false; }
unsigned char FAKE_GLAPI fk_is_enabled(unsigned what) { return fake.on[what] ? 1 : 0; }
void FAKE_GLAPI fk_depth_func(unsigned f) { fake.depth_func = static_cast<int>(f); }
void FAKE_GLAPI fk_depth_mask(unsigned char on) { fake.depth_writes = on; }
void FAKE_GLAPI fk_get_booleanv(unsigned name, unsigned char* out) {
    if (name == 0x0B72) *out = fake.depth_writes;
}
void FAKE_GLAPI fk_use(unsigned program) { fake.program = program; }
void FAKE_GLAPI fk_array(unsigned array) { fake.array = array; }
void FAKE_GLAPI fk_active(unsigned unit) { fake.unit = static_cast<int>(unit) - 0x84C0; }
void FAKE_GLAPI fk_texture(unsigned target, unsigned texture) {
    if (target == 0x0DE1) fake.textures[fake.unit] = texture;
}
unsigned FAKE_GLAPI fk_complete(unsigned) { return 0x8CD5; }
void FAKE_GLAPI fk_get_integerv(unsigned name, int* out) {
    *out = 0;
    if (name == 0x821B || name == 0x821C) *out = 3;
    if (name == 0x0B74) *out = fake.depth_func;
    if (name == 0x84E0) *out = 0x84C0 + fake.unit;
    if (name == 0x8069) *out = static_cast<int>(fake.textures[fake.unit]);
    if (name == 0x8B8D) *out = static_cast<int>(fake.program);
    if (name == 0x85B5) *out = static_cast<int>(fake.array);
}
void FAKE_GLAPI fk_draw_elements(unsigned mode, int count, unsigned type, const void*) {
    CHECK(mode == 4 && count == 36 && type == 0x1405);
    CHECK(fake.on[0x0B71] && !fake.on[0x0B44] && !fake.on[0x0BE2]);  // depth test, no culling, no blending
    CHECK(fake.depth_func == 0x0203 && fake.depth_writes == 0);      // GL_LEQUAL
    CHECK(fake.array != 0 && fake.program != 0);
    fake.draws++;
    fake.drawn = fake.values;
    fake.drawn_textures = fake.textures;
}
void FAKE_GLAPI fk_nothing() {}

cx_gl_proc fake_proc(const char* name) {
    static const std::map<std::string, cx_gl_proc> table = {
        {"glCreateShader", reinterpret_cast<cx_gl_proc>(&fk_create)},
        {"glCreateProgram", reinterpret_cast<cx_gl_proc>(&fk_create_program)},
        {"glShaderSource", reinterpret_cast<cx_gl_proc>(&fk_source)},
        {"glAttachShader", reinterpret_cast<cx_gl_proc>(&fk_attach)},
        {"glGetShaderiv", reinterpret_cast<cx_gl_proc>(&fk_ok)},
        {"glGetProgramiv", reinterpret_cast<cx_gl_proc>(&fk_ok)},
        {"glGetUniformLocation", reinterpret_cast<cx_gl_proc>(&fk_location)},
        {"glUniform1i", reinterpret_cast<cx_gl_proc>(&fk_1i)},
        {"glUniform1f", reinterpret_cast<cx_gl_proc>(&fk_1f)},
        {"glUniform3f", reinterpret_cast<cx_gl_proc>(&fk_3f)},
        {"glUniformMatrix4fv", reinterpret_cast<cx_gl_proc>(&fk_m4)},
        {"glGenVertexArrays", reinterpret_cast<cx_gl_proc>(&fk_gen)},
        {"glGenBuffers", reinterpret_cast<cx_gl_proc>(&fk_gen)},
        {"glGenTextures", reinterpret_cast<cx_gl_proc>(&fk_gen)},
        {"glGenFramebuffers", reinterpret_cast<cx_gl_proc>(&fk_gen)},
        {"glCheckFramebufferStatus", reinterpret_cast<cx_gl_proc>(&fk_complete)},
        {"glEnable", reinterpret_cast<cx_gl_proc>(&fk_enable)},
        {"glDisable", reinterpret_cast<cx_gl_proc>(&fk_disable)},
        {"glIsEnabled", reinterpret_cast<cx_gl_proc>(&fk_is_enabled)},
        {"glDepthFunc", reinterpret_cast<cx_gl_proc>(&fk_depth_func)},
        {"glDepthMask", reinterpret_cast<cx_gl_proc>(&fk_depth_mask)},
        {"glGetBooleanv", reinterpret_cast<cx_gl_proc>(&fk_get_booleanv)},
        {"glUseProgram", reinterpret_cast<cx_gl_proc>(&fk_use)},
        {"glBindVertexArray", reinterpret_cast<cx_gl_proc>(&fk_array)},
        {"glActiveTexture", reinterpret_cast<cx_gl_proc>(&fk_active)},
        {"glBindTexture", reinterpret_cast<cx_gl_proc>(&fk_texture)},
        {"glGetIntegerv", reinterpret_cast<cx_gl_proc>(&fk_get_integerv)},
        {"glDrawElements", reinterpret_cast<cx_gl_proc>(&fk_draw_elements)},
    };
    if (std::strcmp(name, "glGetStringi") == 0) return nullptr;
    const auto at = table.find(name);
    return at != table.end() ? at->second : reinterpret_cast<cx_gl_proc>(&fk_nothing);
}

// ---- the test ---------------------------------------------------------------------------------------------------------

// A frame whose every number is another one.
msk_frame numbered() {
    msk_frame f{};
    float n = 1.0f;
    const auto fill = [&n](void* at, size_t bytes) {
        auto* to = static_cast<unsigned char*>(at);
        for (size_t i = 0; i < bytes; i += 4, n += 1.0f) std::memcpy(to + i, &n, 4);
    };
    fill(&f.celestial.day_progress, sizeof f.celestial - 16);
    fill(&f.sky, sizeof f.sky);
    fill(f.projection, sizeof f.projection);
    fill(f.view, sizeof f.view);
    fill(f.eye, sizeof f.eye);
    f.time = 0.25f, f.view_altitude = 0.5f, f.aureole = 0.75f, f.tone_mapper = 1;
    return f;
}

bool is(const char* uniform, std::initializer_list<float> v) {
    const auto at = fake.drawn.find(uniform);
    const bool same = at != fake.drawn.end() && std::ranges::equal(at->second, v);
    if (!same) std::fprintf(stderr, "uniform %s is wrong\n", uniform);
    return same;
}
bool is3(const char* uniform, const float v[3]) { return is(uniform, {v[0], v[1], v[2]}); }

void test() {
    const std::string vertex = shader("/shaders/sky/sky.vert"), fragment = shader("/shaders/sky/sky.frag"),
                      fullscreen = shader("/shaders/postfx/fullscreen.vert"),
                      transmittance = shader("/shaders/sky/atmosphere/transmittance_lut.frag"),
                      multi = shader("/shaders/sky/atmosphere/multiscatter_lut.frag"),
                      view = shader("/shaders/sky/atmosphere/skyview_lut.frag"), moon = file("/textures/sky/moon.png");
    msk_sources sources{vertex.c_str(),
                        fragment.c_str(),
                        fullscreen.c_str(),
                        transmittance.c_str(),
                        multi.c_str(),
                        view.c_str(),
                        reinterpret_cast<const uint8_t*>(moon.data()),
                        static_cast<int64_t>(moon.size())};
    CHECK(msk_create(&sources) == nullptr && std::strstr(msk_last_error(), "cx_gl_load") != nullptr);
    CHECK(cx_gl_load(&fake_proc) == CX_OK);
    CHECK(msk_create(nullptr) == nullptr);

    msk_sources broken = sources;
    broken.moon_size = 20;
    CHECK(msk_create(&broken) == nullptr && std::strstr(msk_last_error(), "moon") != nullptr);
    broken = sources;
    broken.fragment = fullscreen.c_str();
    CHECK(msk_create(&broken) == nullptr && std::strstr(msk_last_error(), "sunDirection") != nullptr);

    msk_sky* sky = msk_create(&sources);
    CHECK(sky != nullptr);
    if (sky == nullptr) {
        std::fprintf(stderr, "%s\n", msk_last_error());
        return;
    }
    const msk_frame f = numbered();
    CHECK(msk_draw(nullptr, &f) == MSK_ERR_ARG && msk_draw(sky, nullptr) == MSK_ERR_ARG);

    // A host that leaves everything the other way round.
    fake.on = {{0x0B71, false}, {0x0B44, true}, {0x0BE2, true}};
    fake.unit = 3;
    fake.textures = {{0, 901}, {1, 902}, {2, 903}, {3, 904}};
    mgs_guard(1);
    CHECK(msk_draw(sky, &f) == MSK_OK);
    mgs_guard(0);
    CHECK(mgs_checked() > 0 && std::string(mgs_report()).empty());
    CHECK(fake.draws == 1 && fake.program == 0 && fake.array == 0 && fake.unit == 3);
    CHECK(!fake.on[0x0B71] && fake.on[0x0B44] && fake.on[0x0BE2] && fake.depth_func == 0x0204 && fake.depth_writes == 1);
    for (int unit = 0; unit < 4; unit++) CHECK(fake.textures[unit] == 901u + static_cast<unsigned>(unit));

    const matm_sky_state& s = f.sky;
    CHECK(is("projectionMatrix", {f.projection[0], f.projection[5], f.projection[15]}));
    CHECK(is("viewMatrix", {f.view[0], f.view[5], f.view[15]}));
    CHECK(is3("cameraPosition", f.eye));
    CHECK(is3("sunDirection", s.sun_direction));
    CHECK(is3("moonDirection", s.moon_direction));
    CHECK(is("moonLight", {s.moon_light}));
    CHECK(is3("zenithColor", s.clear_zenith));
    CHECK(is("daylight", {s.daylight}));
    CHECK(is("seaHorizon", {s.sea_horizon}));
    CHECK(is3("celestialPole", f.celestial.pole));
    CHECK(is("skyAngle", {f.celestial.sky_angle}));
    CHECK(is("time", {0.25f}));
    CHECK(is("exposure", {s.exposure}));
    CHECK(is("toneMapper", {1.0f}));
    CHECK(is("paintedSky", {s.painted}));
    CHECK(is3("horizonColor", s.clear_horizon));
    CHECK(is3("sunsetColor", s.sunset_color));
    CHECK(is("sunsetCoverage", {s.sunset_coverage}));
    CHECK(is3("sunGlow", s.sun_glow));
    CHECK(is3("sunColor", s.sun_color));
    CHECK(is3("earthShadowColor", s.earth_shadow));
    CHECK(is("earthShadowHeight", {s.earth_shadow_height}));
    CHECK(is("twilightBand", {s.twilight_band}));
    CHECK(is("aerosol", {s.aerosol}));
    CHECK(is("aureole", {0.75f}));
    // The moon on unit 0, the atmosphere's tables on 1 to 3, each sampler on its own.
    CHECK(is("moonTexture", {0.0f}) && is("transmittanceLut", {1.0f}) && is("sunSkyView", {2.0f}) && is("moonSkyView", {3.0f}));
    for (int unit = 0; unit < 4; unit++) CHECK(fake.drawn_textures[unit] != 0 && fake.drawn_textures[unit] < 900);
    CHECK(is("viewHeight", {6360.5f}));
    msk_destroy(sky);
    msk_destroy(nullptr);

    // Dithered against banding: one TPDF dither a pixel, added in working space to the physical and to the painted sky.
    CHECK(fragment.find("vec3 dither = vec3(ditherTpdf(gl_FragCoord.xy));") != std::string::npos);
    CHECK(fragment.find("working += dither * (1.0 - paintedSky);") != std::string::npos);
    CHECK(fragment.find("paintedSkyColor(direction, pixel, paintedDisc) + dither") != std::string::npos);
}

}  // namespace

int main() {
    CHECK(msk_abi_version() == MSK_ABI_VERSION);
    test();
    if (failures != 0) {
        std::fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    std::puts("sky: ok");
    return 0;
}
