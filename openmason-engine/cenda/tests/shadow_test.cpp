// Mason shadow passes (msd_*, OpenMason #192) over a fake GL that keeps buffers, textures and uniforms and records what
// each instanced draw reads. Plain CHECKs.

#include "cenda/render.h"
#include "mason/gl_state.h"
#include "mason/shadow.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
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

// ---- the fake GL --------------------------------------------------------------------------------

using Enum = unsigned int;
constexpr Enum kTexBuffer = 0x8C2A, kTexArray = 0x8C1A;
constexpr Enum kDepthClamp = 0x864F;
constexpr int kBlockUnit = 1, kQuadUnit = 7, kModelUnit = 31, kShadowUnit = 6;

// One model as the vertex shader sees it.
struct Drawn {
    unsigned array;
    int first_index;
    int indices;
    float base_x;             // its base matrix' translation
    float joint_x;            // its first joint's
    std::vector<float> weights;
    unsigned influences;
    unsigned map;             // the depth array and layer it goes into
    int layer;
    bool clamped;             // GL_DEPTH_CLAMP was on
};

struct Fake {
    std::map<unsigned, std::vector<unsigned char>> buffers;
    std::map<Enum, unsigned> bound;
    std::map<unsigned, unsigned> texture_buffer;
    std::map<std::pair<unsigned, Enum>, unsigned> units;  // (unit, target) -> texture
    std::map<unsigned, unsigned> samplers;                // unit -> sampler
    std::map<int, int> ints;                              // uniform location -> value
    std::map<Enum, bool> on;
    std::map<std::string, int> locations;
    unsigned array = 0, active = 0, program = 0, next = 100;
    unsigned draw_fbo = 0, read_fbo = 0;
    std::map<unsigned, std::pair<unsigned, int>> attached;  // framebuffer -> texture, layer
    int viewport[4] = {1, 2, 3, 4};
    std::vector<Drawn> draws;
    int calls = 0;
    int clears = 0;
    int blits = 0;
} fake;

int location(const char* name) {
    auto [at, added] = fake.locations.emplace(name, static_cast<int>(fake.locations.size()) + 1);
    return at->second;
}

void FAKE_GLAPI fk_gen(int n, unsigned* out) {
    for (int i = 0; i < n; i++) out[i] = fake.next++;
}
void FAKE_GLAPI fk_bind_buffer(Enum t, unsigned id) { fake.bound[t] = id; }
void FAKE_GLAPI fk_buffer_data(Enum t, std::ptrdiff_t size, const void*, Enum) {
    fake.buffers[fake.bound[t]].assign(static_cast<size_t>(size), 0);
}
void FAKE_GLAPI fk_buffer_sub_data(Enum t, std::ptrdiff_t at, std::ptrdiff_t size, const void* data) {
    std::vector<unsigned char>& b = fake.buffers[fake.bound[t]];
    CHECK(static_cast<size_t>(at + size) <= b.size() && b.size() <= size_t{65536} * 16);
    std::memcpy(b.data() + at, data, static_cast<size_t>(size));
}
void FAKE_GLAPI fk_active(Enum unit) { fake.active = unit - 0x84C0; }
void FAKE_GLAPI fk_bind_texture(Enum t, unsigned id) { fake.units[{fake.active, t}] = id; }
void FAKE_GLAPI fk_bind_sampler(unsigned unit, unsigned id) { fake.samplers[unit] = id; }
void FAKE_GLAPI fk_tex_buffer(Enum, Enum, unsigned buffer) {
    fake.texture_buffer[fake.units[{fake.active, kTexBuffer}]] = buffer;
}
void FAKE_GLAPI fk_bind_array(unsigned id) { fake.array = id; }
void FAKE_GLAPI fk_use_program(unsigned id) { fake.program = id; }
void FAKE_GLAPI fk_uniform1i(int at, int v) { fake.ints[at] = v; }
void FAKE_GLAPI fk_enable(Enum what) { fake.on[what] = true; }
void FAKE_GLAPI fk_disable(Enum what) { fake.on[what] = false; }
unsigned char FAKE_GLAPI fk_is_enabled(Enum what) { return fake.on[what] ? 1 : 0; }
void FAKE_GLAPI fk_bind_framebuffer(Enum t, unsigned id) {
    if (t != 0x8CA8) fake.draw_fbo = id;
    if (t != 0x8CA9) fake.read_fbo = id;
}
void FAKE_GLAPI fk_attach(Enum t, Enum, unsigned texture, int, int layer) {
    fake.attached[t == 0x8CA8 ? fake.read_fbo : fake.draw_fbo] = {texture, layer};
}
Enum FAKE_GLAPI fk_status(Enum) { return 0x8CD5; }
void FAKE_GLAPI fk_viewport(int x, int y, int w, int h) {
    const int v[4] = {x, y, w, h};
    std::copy_n(v, 4, fake.viewport);
}
void FAKE_GLAPI fk_clear(unsigned) { fake.clears++; }
void FAKE_GLAPI fk_blit(int, int, int, int, int, int, int, int, unsigned, Enum) { fake.blits++; }

template <typename T>
T fetch(int unit, size_t element) {
    const std::vector<unsigned char>& b = fake.buffers[fake.texture_buffer[fake.units[{static_cast<unsigned>(unit), kTexBuffer}]]];
    T v{};
    CHECK((element + 1) * sizeof(T) <= b.size());
    if ((element + 1) * sizeof(T) <= b.size()) std::memcpy(&v, b.data() + element * sizeof(T), sizeof(T));
    return v;
}

void FAKE_GLAPI fk_draw_instanced(Enum, int count, Enum, const void* offset, int instances) {
    fake.calls++;
    const int weights = fake.ints[location("u_weights")];
    for (int i = 0; i < instances; i++) {
        const auto pose = static_cast<size_t>(
            fetch<int32_t>(kModelUnit + 3, static_cast<size_t>(fake.ints[location("u_first")] + i)));
        Drawn d{};
        d.array = fake.array;
        d.first_index = static_cast<int>(reinterpret_cast<intptr_t>(offset) / 4);
        d.indices = count;
        d.base_x = fetch<float>(kModelUnit, pose * 4 + 12);
        d.joint_x = fetch<float>(kModelUnit, pose * 4 + 16 + 12);
        d.influences = fake.units[{kModelUnit + 1, kTexBuffer}];
        for (size_t w = 0; weights != 0 && w < 5; w++) {
            d.weights.push_back(fetch<float>(kModelUnit, (pose + static_cast<size_t>(weights)) * 4 + w));
        }
        d.map = fake.attached[fake.draw_fbo].first;
        d.layer = fake.attached[fake.draw_fbo].second;
        d.clamped = fake.on[kDepthClamp];
        fake.draws.push_back(d);
    }
}
void FAKE_GLAPI fk_get_integerv(Enum name, int* out) {
    *out = 0;
    if (name == 0x821B) *out = 4;
    if (name == 0x821C) *out = 1;
    if (name == 0x85B5) *out = static_cast<int>(fake.array);
    if (name == 0x84E0) *out = static_cast<int>(fake.active + 0x84C0);
    if (name == 0x8B8D) *out = static_cast<int>(fake.program);
    if (name == 0x8C2C) *out = static_cast<int>(fake.units[{fake.active, kTexBuffer}]);
    if (name == 0x8C1D) *out = static_cast<int>(fake.units[{fake.active, kTexArray}]);
    if (name == 0x8919) *out = static_cast<int>(fake.samplers[fake.active]);
    if (name == 0x8CA6) *out = static_cast<int>(fake.draw_fbo);
    if (name == 0x8CAA) *out = static_cast<int>(fake.read_fbo);
    if (name == 0x0BA2) std::copy_n(fake.viewport, 4, out);
}
unsigned FAKE_GLAPI fk_create(Enum) { return fake.next++; }
unsigned FAKE_GLAPI fk_create_program() { return fake.next++; }
void FAKE_GLAPI fk_get_iv(unsigned, Enum name, int* out) { *out = name == 0x8B81 || name == 0x8B82 ? 1 : 0; }
int FAKE_GLAPI fk_location(unsigned, const char* name) { return location(name); }
void FAKE_GLAPI fk_nothing() {}

template <typename F>
cx_gl_proc proc(F* f) {
    return reinterpret_cast<cx_gl_proc>(f);
}

cx_gl_proc fake_proc(const char* name) {
    static const std::map<std::string, cx_gl_proc> known = {
        {"glGenBuffers", proc(&fk_gen)},
        {"glGenTextures", proc(&fk_gen)},
        {"glGenFramebuffers", proc(&fk_gen)},
        {"glGenVertexArrays", proc(&fk_gen)},
        {"glBindBuffer", proc(&fk_bind_buffer)},
        {"glBufferData", proc(&fk_buffer_data)},
        {"glBufferSubData", proc(&fk_buffer_sub_data)},
        {"glActiveTexture", proc(&fk_active)},
        {"glBindTexture", proc(&fk_bind_texture)},
        {"glBindSampler", proc(&fk_bind_sampler)},
        {"glTexBuffer", proc(&fk_tex_buffer)},
        {"glBindVertexArray", proc(&fk_bind_array)},
        {"glUseProgram", proc(&fk_use_program)},
        {"glUniform1i", proc(&fk_uniform1i)},
        {"glEnable", proc(&fk_enable)},
        {"glDisable", proc(&fk_disable)},
        {"glIsEnabled", proc(&fk_is_enabled)},
        {"glBindFramebuffer", proc(&fk_bind_framebuffer)},
        {"glFramebufferTextureLayer", proc(&fk_attach)},
        {"glCheckFramebufferStatus", proc(&fk_status)},
        {"glViewport", proc(&fk_viewport)},
        {"glClear", proc(&fk_clear)},
        {"glBlitFramebuffer", proc(&fk_blit)},
        {"glDrawElementsInstanced", proc(&fk_draw_instanced)},
        {"glGetIntegerv", proc(&fk_get_integerv)},
        {"glCreateShader", proc(&fk_create)},
        {"glCreateProgram", proc(&fk_create_program)},
        {"glGetShaderiv", proc(&fk_get_iv)},
        {"glGetProgramiv", proc(&fk_get_iv)},
        {"glGetUniformLocation", proc(&fk_location)},
        {"glGetStringi", nullptr},
    };
    auto at = known.find(name);
    return at != known.end() ? at->second : proc(&fk_nothing);
}

// ---- a scene ------------------------------------------------------------------------------------

constexpr int64_t kOrigin[3] = {int64_t{1} << 40, 0, -64};  // far out: culling must stay exact

msd_caster at(double x, double y, double z, float radius, uint32_t views, float margin = -1.0F) {
    msd_caster c{};
    c.center[0] = static_cast<double>(kOrigin[0]) + x;
    c.center[1] = static_cast<double>(kOrigin[1]) + y;
    c.center[2] = static_cast<double>(kOrigin[2]) + z;
    c.radius = radius;
    c.sun_margin = margin;
    c.views = views;
    return c;
}

// Looks down from above: x and z within `half` of the middle, y -100 .. 100.
msd_sun_view above(float x, float z, float half, int32_t layer) {
    msd_sun_view v{};
    v.view_projection[0] = 1 / half;     // clip x = x
    v.view_projection[9] = 1 / half;     // clip y = z
    v.view_projection[6] = -1 / 100.0F;  // clip z = -y
    v.view_projection[12] = -x / half;
    v.view_projection[13] = -z / half;
    v.view_projection[15] = 1;
    v.center[0] = x;
    v.center[2] = z;
    v.radius = half;
    v.layer = layer;
    return v;
}

struct Pose {
    float joints[2][16] = {};
    float base[16] = {};
    float weights[5] = {0.1F, 0.2F, 0.3F, 0.4F, 0.5F};
    std::vector<int32_t> ranges{6, 30};
    msd_model model{};

    Pose(unsigned array, float base_x, float joint_x) {
        for (auto& j : joints) j[0] = j[5] = j[10] = j[15] = 1;
        base[0] = base[5] = base[10] = base[15] = 1;
        joints[0][12] = joint_x;
        base[12] = base_x;
        model.vertex_array = array;
        model.influences = 900 + array;
        model.joint_count = 2;
    }
    const msd_model* get() {
        model.range_count = static_cast<int32_t>(ranges.size() / 2);
        model.ranges = ranges.data();
        model.joints = joints[0];
        model.base = base;
        model.morph_weights = weights;
        return &model;
    }
};

std::vector<int32_t> wanted(msd_pass* pass) {
    std::vector<int32_t> out(16);
    const int32_t n = msd_casters_wanted(pass, out.data(), 16);
    CHECK(n >= 0);
    out.resize(static_cast<size_t>(std::max(n, 0)));
    std::sort(out.begin(), out.end());
    return out;
}

msd_pass* make() {
    const msd_desc d{kBlockUnit, kQuadUnit, kModelUnit, 0};
    msd_pass* pass = msd_create(&d);
    CHECK(pass != nullptr);
    const msd_sun_settings sun{1024, 3, 2.0F, 4.0F};
    CHECK(msd_sun_set(pass, &sun) == MSD_OK);
    return pass;
}

// What a host leaves bound, and expects back.
void host_state() {
    fake.units[{kBlockUnit, kTexArray}] = 55;
    fake.samplers[kBlockUnit] = 66;
    fake.active = 9;
    fake.program = 77;
    fake.array = 88;
    fake.draw_fbo = 11;
    fake.read_fbo = 12;
    const int v[4] = {5, 6, 70, 80};
    std::copy_n(v, 4, fake.viewport);
    fake.on = {{0x0BE2, true}, {0x0B71, false}, {0x0B44, true}, {0x8037, false}, {kDepthClamp, false}};
}
void check_host_state() {
    CHECK((fake.units[{kBlockUnit, kTexArray}] == 55) && fake.samplers[kBlockUnit] == 66);
    CHECK(fake.active == 9 && fake.program == 77 && fake.array == 88);
    CHECK(fake.draw_fbo == 11 && fake.read_fbo == 12 && fake.viewport[2] == 70 && fake.viewport[3] == 80);
    CHECK(fake.on[0x0BE2] && !fake.on[0x0B71] && fake.on[0x0B44] && !fake.on[0x8037] && !fake.on[kDepthClamp]);
    for (unsigned u = kModelUnit; u < kModelUnit + 4; u++) CHECK((fake.units[{u, kTexBuffer}] == 0));
    CHECK(fake.bound[kTexBuffer] == 0);
}

void test_arguments() {
    const msd_desc twice{31, 7, 31, 0};
    const msd_desc quads{1, 33, 31, 0};
    CHECK(msd_create(nullptr) == nullptr && msd_create(&twice) == nullptr && msd_create(&quads) == nullptr);
    const msd_desc fine{1, 7, 31, 0};
    msd_pass* pass = msd_create(&fine);
    const msd_sun_view view = above(0, 0, 10, 0);
    CHECK(msd_sun_plan(pass, kOrigin, &view, 1) == MSD_ERR_STATE);  // no map yet
    const msd_sun_settings none{8, 3, 0, 0};
    const msd_sun_settings many{1024, 9, 0, 0};
    CHECK(msd_sun_set(pass, &none) == MSD_ERR_ARG && msd_sun_set(pass, &many) == MSD_ERR_ARG);
    const msd_sun_settings sun{64, 2, 0, 0};
    CHECK(msd_sun_set(pass, &sun) == MSD_OK);
    const msd_sun_view beyond = above(0, 0, 10, 2);
    CHECK(msd_sun_plan(pass, kOrigin, &beyond, 1) == MSD_ERR_ARG);
    msd_caster bad = at(0, 0, 0, 1, MSD_SUN);
    bad.center[1] = std::nan("");
    CHECK(msd_casters_add(pass, &bad, 1) == MSD_ERR_ARG);
    bad = at(0, 0, 0, 1, 4);
    CHECK(msd_casters_add(pass, &bad, 1) == MSD_ERR_ARG && std::strstr(msd_last_error(), "caster 0") != nullptr);
    Pose pose(1, 0, 0);
    CHECK(msd_casters_model(pass, 0, pose.get()) == MSD_ERR_ARG);  // no such caster
    const msd_caster good = at(0, 0, 0, 1, MSD_SUN);
    CHECK(msd_casters_add(pass, &good, 1) == 0 && msd_casters_add(pass, &good, 1) == 1);
    pose.model.joint_count = 0;
    CHECK(msd_casters_model(pass, 0, pose.get()) == MSD_ERR_ARG);
    pose.model.joint_count = 2;
    pose.ranges = {-1, 3};
    CHECK(msd_casters_model(pass, 0, pose.get()) == MSD_ERR_ARG);
    mlt_pshadow_settings s;
    mlt_pshadow_settings_default(&s);
    mlt_pshadow* shadows = mlt_pshadow_create(&s);
    CHECK(msd_point_draw(pass, nullptr, shadows, 0, kShadowUnit) == MSD_ERR_STATE);  // not planned
    if (cx_gl_loaded() == 0) CHECK(msd_sun_draw(pass, nullptr, 0) == MSD_ERR_GL);
    mlt_pshadow_destroy(shadows);
    msd_destroy(pass);
}

void test_sun() {
    msd_pass* pass = make();
    const std::array<msd_caster, 6> casters = {
        at(0, 0, 0, 1, MSD_SUN),          // in both views
        at(0, 0, 0, 1, MSD_POINT),        // not the sun's
        at(30, 0, 0, 1, MSD_SUN),         // in the wide view only
        at(12, 0, 0, 5, MSD_SUN, 1),      // the narrow view's volume holds it, the margin does not
        at(12, 0, 0, 5, MSD_SUN),         // .. and without a margin
        at(500, 0, 0, 1, MSD_SUN),        // nowhere
    };
    CHECK(msd_casters_add(pass, casters.data(), 6) == 0);
    const msd_sun_view views[2] = {above(0, 0, 10, 0), above(0, 0, 100, 2)};
    CHECK(msd_sun_plan(pass, kOrigin, views, 2) == MSD_OK);
    CHECK((wanted(pass) == std::vector<int32_t>{0, 2, 3, 4}));
    CHECK(wanted(pass).empty());

    // 0 is a body in two models, 2 and 4 share buffers with its first; 3 turned out to draw nothing.
    Pose body(20, 1, 10);
    Pose coat(21, 1, 10);
    coat.model.morph_records = 950;
    coat.model.morph_count = 5;
    coat.ranges = {0, 3, 9, 6};
    Pose other(20, 2, 11);
    Pose third(20, 3, 12);
    CHECK(msd_casters_model(pass, 0, body.get()) == MSD_OK && msd_casters_model(pass, 0, coat.get()) == MSD_OK);
    CHECK(msd_casters_model(pass, 2, other.get()) == MSD_OK && msd_casters_model(pass, 4, third.get()) == MSD_OK);

    host_state();
    CHECK(msd_sun_draw(pass, nullptr, 500) == MSD_OK);
    check_host_state();
    // Narrow: 0 and 4 in one call, the coat's two ranges; wide: 0, 2 and 4 in one, the coat again.
    CHECK(fake.calls == 6 && fake.draws.size() == 2 + 2 + 3 + 2 && fake.clears == 2);
    std::vector<float> wide;
    for (const Drawn& d : fake.draws) {
        if (d.array == 20) {
            CHECK(d.first_index == 6 && d.indices == 30 && d.weights.empty() && d.influences == 920);
            CHECK(d.joint_x == d.base_x + 9);
            if (d.layer == 2) wide.push_back(d.base_x);
        } else {
            CHECK(d.array == 21 && d.influences == 921 && d.base_x == 1);
            CHECK((d.weights == std::vector<float>{0.1F, 0.2F, 0.3F, 0.4F, 0.5F}));
        }
    }
    std::sort(wide.begin(), wide.end());
    CHECK((wide == std::vector<float>{1, 2, 3}));
    msd_stats stats;
    CHECK(msd_stats_of(pass, &stats) == MSD_OK);
    CHECK(stats.casters == 6 && stats.models == 4 && stats.views[0] == 2 && stats.draws[0] == 6 && stats.instances[0] == 7);

    fake.active = 3;
    CHECK(msd_sun_bind(pass, 5) == MSD_OK && fake.active == 3);
    CHECK((fake.units[{5, kTexArray}] == fake.draws[0].map));

    // Another size is another map, and what was planned for the old one is gone.
    const unsigned before = fake.draws[0].map;
    const msd_sun_settings larger{2048, 3, 2.0F, 4.0F};
    CHECK(msd_sun_set(pass, &larger) == MSD_OK);
    fake.draws.clear();
    CHECK(msd_sun_draw(pass, nullptr, 500) == MSD_OK && fake.draws.empty());
    CHECK(msd_sun_plan(pass, kOrigin, views, 2) == MSD_OK && wanted(pass).empty());
    CHECK(msd_sun_draw(pass, nullptr, 500) == MSD_OK && fake.draws.size() == 9 && fake.draws[0].map != before);

    // The next frame starts empty; nothing planned, nothing drawn.
    CHECK(msd_casters_clear(pass) == MSD_OK);
    fake.calls = 0;
    CHECK(msd_sun_draw(pass, nullptr, 500) == MSD_OK && fake.calls == 0 && wanted(pass).empty());
    msd_destroy(pass);
}

// A tree far toward a low sun shades the near cascade as it does the far one, whose volume starts nearer to the sun.
void test_before_the_view() {
    msd_pass* pass = make();
    const std::array<msd_caster, 3> casters = {
        at(0, 500, 0, 1, MSD_SUN),   // before the near plane (y 100)
        at(0, -500, 0, 1, MSD_SUN),  // beyond the far one: shades nothing in the view
        at(30, 500, 0, 1, MSD_SUN),  // before it, but beside the view
    };
    CHECK(msd_casters_add(pass, casters.data(), 3) == 0);
    const msd_sun_view view = above(0, 0, 10, 0);
    CHECK(msd_sun_plan(pass, kOrigin, &view, 1) == MSD_OK);
    CHECK((wanted(pass) == std::vector<int32_t>{0}));
    Pose tree(20, 1, 1);
    CHECK(msd_casters_model(pass, 0, tree.get()) == MSD_OK);
    host_state();
    fake.draws.clear();
    CHECK(msd_sun_draw(pass, nullptr, 500) == MSD_OK);
    CHECK(fake.draws.size() == 1 && fake.draws[0].clamped);
    check_host_state();
    msd_destroy(pass);
}

void test_point() {
    msd_pass* pass = make();
    mlt_pshadow_settings s;
    mlt_pshadow_settings_default(&s);
    s.capacity = 2;
    s.radius = 10;
    mlt_pshadow* shadows = mlt_pshadow_create(&s);
    const float lights[6] = {0, 0, 0, 100, 0, 0};
    for (int frame = 0; frame < 3; frame++) {
        fake.draws.clear();
        fake.calls = fake.blits = fake.clears = 0;
        msd_casters_clear(pass);
        const std::array<msd_caster, 4> casters = {
            at(4, 0, 0, 0.5F, MSD_POINT),            // +x of the first light
            at(0, 0.5, 0, 0.2F, MSD_POINT),          // carries it: excluded there
            at(0, 0, 40, 0.5F, MSD_POINT),           // out of everyone's reach
            at(97, 0, 0, 0.5F, MSD_SUN | MSD_POINT)  // -x of the second
        };
        // The sun sees the last one: its pose serves both passes.
        CHECK(msd_casters_add(pass, casters.data(), frame == 2 ? 0 : 4) == 0);
        const msd_sun_view view = above(97, 0, 10, 0);
        CHECK(msd_sun_plan(pass, kOrigin, &view, 1) == MSD_OK);
        Pose seen(30, 7, 7);
        if (frame < 2) {
            CHECK((wanted(pass) == std::vector<int32_t>{3}));
            CHECK(msd_casters_model(pass, 3, seen.get()) == MSD_OK);
        }
        CHECK(msd_sun_draw(pass, nullptr, 500) == MSD_OK);
        const int sun_calls = fake.calls;
        CHECK(sun_calls == (frame < 2 ? 1 : 0));

        const msd_exclusion holder{0, 1};
        CHECK(msd_point_plan(pass, nullptr, shadows, kOrigin, lights, 2, &holder, 1) == MSD_OK);
        Pose near(30, 4, 4);
        if (frame < 2) {
            CHECK((wanted(pass) == std::vector<int32_t>{0}));
            CHECK(msd_casters_model(pass, 0, near.get()) == MSD_OK);
        }
        host_state();
        fake.blits = 0;
        CHECK(msd_point_draw(pass, nullptr, shadows, 500, kShadowUnit) == MSD_OK);
        check_host_state();
        CHECK((fake.units[{kShadowUnit, kTexArray}] != 0));
        std::vector<int> layers;
        for (size_t i = static_cast<size_t>(sun_calls); i < fake.draws.size(); i++) layers.push_back(fake.draws[i].layer);
        // Every live layer is copied once at first; then only the ones casters stand in, and once more when they left.
        if (frame < 2) CHECK((layers == std::vector<int>{0, 7}) && !fake.draws.back().clamped);
        CHECK(fake.blits == (frame == 0 ? 12 : 2));
        CHECK(mlt_pshadow_refreshes(shadows) == 12);
        if (frame < 2) CHECK(fake.draws[static_cast<size_t>(sun_calls)].base_x == 4 && fake.draws.back().base_x == 7);
    }
    mlt_pshadow_destroy(shadows);
    msd_destroy(pass);
}

// More poses than one buffer texture holds, and more casters in a view than one list.
void test_pages() {
    msd_pass* pass = make();
    constexpr int32_t kMany = 6000;  // of 12 texels
    const std::vector<msd_caster> casters(kMany, at(0, 0, 0, 1, MSD_SUN));
    CHECK(msd_casters_add(pass, casters.data(), kMany) == 0);
    std::vector<msd_sun_view> views;
    for (int32_t i = 0; i < 3; i++) views.push_back(above(0, 0, 10, i));
    CHECK(msd_sun_plan(pass, kOrigin, views.data(), 3) == MSD_OK);
    for (int32_t i = 0; i < kMany; i++) {
        Pose p(40, static_cast<float>(i), 0);
        CHECK(msd_casters_model(pass, i, p.get()) == MSD_OK);
    }
    fake.draws.clear();
    fake.calls = 0;
    CHECK(msd_sun_draw(pass, nullptr, 500) == MSD_OK);
    CHECK(fake.calls == 6 && fake.draws.size() == size_t{kMany} * 3);
    std::vector<int> drawn(kMany, 0);
    for (const Drawn& d : fake.draws) drawn[static_cast<size_t>(d.base_x)]++;
    CHECK(std::all_of(drawn.begin(), drawn.end(), [](int n) { return n == 3; }));
    msd_destroy(pass);
}

}  // namespace

int main() {
    CHECK(msd_abi_version() == MSD_ABI_VERSION);
    test_arguments();
    CHECK(cx_gl_load(&fake_proc) == 0);
    mgs_guard(1);
    test_arguments();
    test_sun();
    test_before_the_view();
    test_point();
    test_pages();
    const std::string left = mgs_report();
    if (!left.empty()) std::fprintf(stderr, "left changed: %s\n", left.c_str());
    CHECK(left.empty() && mgs_checked() > 0);
    if (failures == 0) std::puts("shadow_test: ok");
    return failures == 0 ? 0 : 1;
}
