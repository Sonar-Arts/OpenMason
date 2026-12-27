// Mason debug draw (mdd_*, OpenMason #188). Buffers without GL; then the pass over a fake GL that keeps the uploaded
// lines and the calls. What it looks like is DebugDrawGlTest's (Java, a real context). Plain CHECKs.

#include "cenda/render.h"
#include "mason/debug_draw.h"
#include "mason/gl_state.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <map>
#include <string>
#include <thread>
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

// ---- the fake GL ----------------------------------------------------------------------------------

using Enum = unsigned int;

struct Line {
    float from[3], to[3];
    unsigned char color[4];
    float width;
};

struct Fake {
    std::vector<Line> lines;  // of the last upload to the array buffer
    int uploads = 0, line_draws = 0, line_instances = 0, model_draws = 0;
    std::map<int, std::vector<float>> places;  // the last 4x4 uniform, by location
    std::map<std::string, int> locations;
    std::map<Enum, bool> on;
    std::vector<bool> tested;  // the depth test of each model draw
    std::map<Enum, unsigned> bound;
    unsigned array = 0, program = 0, next = 100;
    int depth_func = 0x0207, polygon_mode = 0x1B01;
    int blend[4] = {1, 0, 1, 0};
    float offset[2] = {0, 0};
    unsigned char depth_writes = 1;
    bool wrote_depth = false, blended = false;
} fake;

int location(const std::string& name) {
    return fake.locations.emplace(name, static_cast<int>(fake.locations.size()) + 1).first->second;
}

void FAKE_GLAPI fk_gen(int n, unsigned* out) {
    for (int i = 0; i < n; i++) out[i] = fake.next++;
}
void FAKE_GLAPI fk_bind_buffer(Enum target, unsigned id) { fake.bound[target] = id; }
void FAKE_GLAPI fk_buffer_data(Enum target, std::ptrdiff_t size, const void* data, Enum usage) {
    if (target != 0x8892 || usage != 0x88E0 || data == nullptr) return;  // ARRAY_BUFFER, STREAM_DRAW
    fake.uploads++;
    fake.lines.resize(static_cast<size_t>(size) / sizeof(Line));
    std::memcpy(fake.lines.data(), data, static_cast<size_t>(size));
}
void* FAKE_GLAPI fk_map(Enum, std::ptrdiff_t, std::ptrdiff_t, unsigned) { return nullptr; }  // poses go by glBufferSubData
void FAKE_GLAPI fk_draw_arrays_instanced(Enum mode, int first, int count, int instances) {
    CHECK(mode == 0x0005 && first == 0 && count == 4);
    fake.line_draws++;
    fake.line_instances += instances;
    fake.wrote_depth = fake.depth_writes != 0;
    fake.blended = fake.on[0x0BE2];
    CHECK(fake.polygon_mode == 0x1B02 && fake.on[0x0B71] && !fake.on[0x0B44]);
}
void FAKE_GLAPI fk_draw_elements(Enum, int, Enum, const void*) {
    fake.model_draws++;
    fake.tested.push_back(fake.on[0x0B71]);
    CHECK(fake.polygon_mode == 0x1B01);
}
void FAKE_GLAPI fk_uniform_matrix(int at, int, unsigned char, const float* v) { fake.places[at].assign(v, v + 16); }
void FAKE_GLAPI fk_bind_array(unsigned id) { fake.array = id; }
void FAKE_GLAPI fk_use_program(unsigned id) { fake.program = id; }
void FAKE_GLAPI fk_enable(Enum what) { fake.on[what] = true; }
void FAKE_GLAPI fk_disable(Enum what) { fake.on[what] = false; }
unsigned char FAKE_GLAPI fk_is_enabled(Enum what) { return fake.on[what] ? 1 : 0; }
void FAKE_GLAPI fk_depth_func(Enum f) { fake.depth_func = static_cast<int>(f); }
void FAKE_GLAPI fk_depth_mask(unsigned char on) { fake.depth_writes = on; }
void FAKE_GLAPI fk_polygon_mode(Enum, Enum m) { fake.polygon_mode = static_cast<int>(m); }
void FAKE_GLAPI fk_polygon_offset(float factor, float units) { fake.offset[0] = factor, fake.offset[1] = units; }
void FAKE_GLAPI fk_blend(Enum a, Enum b, Enum c, Enum d) {
    const Enum v[4] = {a, b, c, d};
    for (int i = 0; i < 4; i++) fake.blend[i] = static_cast<int>(v[i]);
}
void FAKE_GLAPI fk_get_booleanv(Enum name, unsigned char* out) {
    if (name == 0x0B72) *out = fake.depth_writes;
}
void FAKE_GLAPI fk_get_floatv(Enum name, float* out) {
    if (name == 0x8038) *out = fake.offset[0];
    if (name == 0x2A00) *out = fake.offset[1];
}
void FAKE_GLAPI fk_get_integerv(Enum name, int* out) {
    *out = 0;
    if (name == 0x821B) *out = 4;
    if (name == 0x821C) *out = 1;
    if (name == 0x85B5) *out = static_cast<int>(fake.array);
    if (name == 0x84E0) *out = 0x84C0;
    if (name == 0x8B8D) *out = static_cast<int>(fake.program);
    if (name == 0x0B74) *out = fake.depth_func;
    if (name == 0x0B40) *out = fake.polygon_mode;
    if (name == 0x8894) *out = static_cast<int>(fake.bound[0x8892]);
    if (name == 0x80C9) *out = fake.blend[0];
    if (name == 0x80C8) *out = fake.blend[1];
    if (name == 0x80CB) *out = fake.blend[2];
    if (name == 0x80CA) *out = fake.blend[3];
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
        {"glGenVertexArrays", proc(&fk_gen)},
        {"glBindBuffer", proc(&fk_bind_buffer)},
        {"glBufferData", proc(&fk_buffer_data)},
        {"glMapBufferRange", proc(&fk_map)},
        {"glDrawArraysInstanced", proc(&fk_draw_arrays_instanced)},
        {"glDrawElements", proc(&fk_draw_elements)},
        {"glUniformMatrix4fv", proc(&fk_uniform_matrix)},
        {"glBindVertexArray", proc(&fk_bind_array)},
        {"glUseProgram", proc(&fk_use_program)},
        {"glEnable", proc(&fk_enable)},
        {"glDisable", proc(&fk_disable)},
        {"glIsEnabled", proc(&fk_is_enabled)},
        {"glDepthFunc", proc(&fk_depth_func)},
        {"glDepthMask", proc(&fk_depth_mask)},
        {"glPolygonMode", proc(&fk_polygon_mode)},
        {"glPolygonOffset", proc(&fk_polygon_offset)},
        {"glBlendFuncSeparate", proc(&fk_blend)},
        {"glGetBooleanv", proc(&fk_get_booleanv)},
        {"glGetFloatv", proc(&fk_get_floatv)},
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

// ---- shapes ---------------------------------------------------------------------------------------

constexpr float kInfinity = std::numeric_limits<float>::infinity();

mdd_style style(float seconds = 0, uint32_t flags = 0, float width = 1) {
    return {{1, 0.5F, 0, 1}, width, seconds, flags, 0};
}

int32_t lines_of(const mdd_buffer* b) {
    int32_t lines = -1;
    CHECK(mdd_count(b, &lines, nullptr) == MDD_OK);
    return lines;
}

mdd_view view_at(double x, double y, double z) {
    mdd_view v{};
    for (int i = 0; i < 16; i += 5) v.view[i] = v.projection[i] = 1;
    v.origin[0] = x, v.origin[1] = y, v.origin[2] = z;
    return v;
}

void test_refusals() {
    mdd_buffer* b = mdd_buffer_create();
    const double p[6] = {};
    const float up[3] = {0, 1, 0}, none[3] = {};
    const mdd_style good = style();
    mdd_style bad = style(0, 0, 0);
    CHECK(mdd_lines(b, p, 1, &bad) == MDD_ERR_ARG && std::strstr(mdd_last_error(), "width") != nullptr);
    bad = style(-1);
    CHECK(mdd_lines(b, p, 1, &bad) == MDD_ERR_ARG);
    bad = style(std::nanf(""));
    CHECK(mdd_lines(b, p, 1, &bad) == MDD_ERR_ARG);
    CHECK(mdd_lines(b, p, 1, nullptr) == MDD_ERR_ARG && mdd_lines(nullptr, p, 1, &good) == MDD_ERR_ARG);
    CHECK(mdd_lines(b, nullptr, 1, &good) == MDD_ERR_ARG && mdd_lines(b, p, -1, &good) == MDD_ERR_ARG);
    CHECK(mdd_circle(b, p, none, 1, &good) == MDD_ERR_ARG && mdd_circle(b, p, up, -1, &good) == MDD_ERR_ARG);
    CHECK(mdd_sphere(b, p, -1, &good) == MDD_ERR_ARG && mdd_box(b, nullptr, p, &good) == MDD_ERR_ARG);
    const float singular[16] = {};
    CHECK(mdd_frustum(b, singular, p, &good) == MDD_ERR_ARG);
    CHECK(mdd_advance(b, -1) == MDD_ERR_ARG);
    CHECK(mdd_path(b, p, 1, 0, &good) == MDD_OK && mdd_path(b, nullptr, 0, 1, &good) == MDD_OK);  // no line to draw
    CHECK(lines_of(b) == 0);

    // All of a shape or nothing of it.
    const std::vector<double> many(static_cast<size_t>(MDD_MAX_LINES) * 3 - 3);
    CHECK(mdd_points(b, many.data(), MDD_MAX_LINES - 1, &good) == MDD_OK);
    CHECK(mdd_box(b, p, p, &good) == MDD_ERR_FULL && lines_of(b) == MDD_MAX_LINES - 1);
    CHECK(mdd_lines(b, p, 1, &good) == MDD_OK && mdd_lines(b, p, 1, &good) == MDD_ERR_FULL);
    CHECK(mdd_clear(b) == MDD_OK && lines_of(b) == 0);
    mdd_buffer_destroy(b);
}

void test_threads() {
    mdd_buffer* b = mdd_buffer_create();
    std::vector<std::thread> threads;
    for (int t = 0; t < 4; t++) {
        threads.emplace_back([b] {
            const double p[6] = {};
            const mdd_style s = style(kInfinity);
            for (int i = 0; i < 1000; i++) mdd_box(b, p, p + 3, &s);
        });
    }
    for (int i = 0; i < 200; i++) mdd_advance(b, 0.1F);
    for (std::thread& t : threads) t.join();
    CHECK(lines_of(b) == 4 * 1000 * 12);
    mdd_buffer_destroy(b);
}

// ---- the pass -------------------------------------------------------------------------------------

double length(const Line& l) {
    return std::sqrt(std::pow(l.to[0] - l.from[0], 2) + std::pow(l.to[1] - l.from[1], 2) + std::pow(l.to[2] - l.from[2], 2));
}

void test_shapes(mdd_pass* pass) {
    mdd_buffer* b = mdd_buffer_create();
    const mdd_style s = style();
    // Far out, where a float knows no blocks any more: what is uploaded is still exact.
    const double far = 1e12;
    const double low[3] = {far + 1, 10, -far}, high[3] = {far + 3, 14, -far + 8};
    mdd_view view = view_at(far, 0, -far);
    CHECK(mdd_box(b, low, high, &s) == MDD_OK);
    CHECK(mdd_draw(pass, b, &view, nullptr) == 1 && fake.lines.size() == 12);
    double sum = 0;
    int along[3] = {};
    for (const Line& l : fake.lines) {
        sum += length(l);
        for (int a = 0; a < 3; a++) along[a] += l.from[a] != l.to[a] ? 1 : 0;
        CHECK((l.from[0] == 1 || l.from[0] == 3) && (l.from[1] == 10 || l.from[1] == 14) && (l.from[2] == 0 || l.from[2] == 8));
    }
    CHECK(sum == 4 * (2 + 4 + 8) && along[0] == 4 && along[1] == 4 && along[2] == 4);
    // The origin moves, the box does not.
    view = view_at(far + 64, 0, -far);
    CHECK(mdd_draw(pass, b, &view, nullptr) == 1 && fake.lines[0].from[0] == 1 - 64);
    mdd_clear(b);

    const double path[] = {0, 0, 0, 1, 0, 0, 1, 2, 0};
    view = view_at(0, 0, 0);
    CHECK(mdd_path(b, path, 3, 0, &s) == MDD_OK && lines_of(b) == 2);
    CHECK(mdd_path(b, path, 3, 1, &s) == MDD_OK && lines_of(b) == 5);
    CHECK(mdd_points(b, path, 3, &s) == MDD_OK && lines_of(b) == 8);
    mdd_draw(pass, b, &view, nullptr);
    CHECK(fake.lines[4].from[1] == 2 && fake.lines[4].to[0] == 0 && fake.lines[4].to[1] == 0);  // closed
    CHECK(length(fake.lines[7]) == 0 && fake.lines[7].from[1] == 2);
    mdd_clear(b);

    const double center[3] = {5, 6, 7};
    const float normal[3] = {1, 2, -2};
    CHECK(mdd_circle(b, center, normal, 3, &s) == MDD_OK);
    CHECK(mdd_sphere(b, center, 3, &s) == MDD_OK);
    mdd_draw(pass, b, &view, nullptr);
    CHECK(fake.lines.size() == 32 * 4);
    for (size_t i = 0; i < fake.lines.size(); i++) {
        const Line& l = fake.lines[i];
        const double d[3] = {l.from[0] - center[0], l.from[1] - center[1], l.from[2] - center[2]};
        CHECK(std::abs(std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]) - 3) < 1e-5);
        if (i < 32) CHECK(std::abs(d[0] * normal[0] + d[1] * normal[1] + d[2] * normal[2]) < 1e-5);
        const Line& next = fake.lines[i % 32 == 31 ? i - 31 : i + 1];
        CHECK(std::memcmp(l.to, next.from, sizeof l.to) == 0);  // no gap
    }
    mdd_clear(b);

    // A camera at (0, 0, 10) looking down -Z, 90 degrees, 1 .. 1000.
    const float n = 1, f = 1000;
    const float looking[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, -(f + n) / (f - n), -1, 0, 0, -2 * f * n / (f - n), 0};
    const double eye[3] = {0, 0, 10};
    CHECK(mdd_frustum(b, looking, eye, &s) == MDD_OK);
    mdd_draw(pass, b, &view, nullptr);
    float nearest = -1e9F, farthest = 1e9F, widest = 0;
    for (const Line& l : fake.lines) {
        nearest = std::max(nearest, l.from[2]), farthest = std::min(farthest, l.to[2]), widest = std::max(widest, l.to[0]);
    }
    CHECK(fake.lines.size() == 12 && std::abs(nearest - 9) < 1e-3F);
    CHECK(std::abs(farthest + 990) < 0.5F && std::abs(widest - 1000) < 0.5F);
    const float endless[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, -1, -1, 0, 0, -2 * n, 0};
    CHECK(mdd_frustum(b, endless, eye, &s) == MDD_ERR_ARG);
    mdd_buffer_destroy(b);
}

void test_lifetimes(mdd_pass* pass) {
    mdd_buffer* b = mdd_buffer_create();
    const mdd_view view = view_at(0, 0, 0);
    const double p[6] = {0, 0, 0, 1, 1, 1};
    const mdd_style once = style(), second = style(1), always = style(kInfinity);
    mdd_lines(b, p, 1, &once);
    mdd_lines(b, p, 1, &second);
    mdd_lines(b, p, 1, &always);
    CHECK(mdd_advance(b, 10) == MDD_OK && lines_of(b) == 3);  // nobody has seen them yet
    mdd_draw(pass, b, &view, nullptr);
    mdd_draw(pass, b, &view, nullptr);  // a second view of the same frame
    CHECK(fake.lines.size() == 3);
    mdd_lines(b, p, 1, &once);  // too late for this frame
    mdd_advance(b, 0.6F);
    CHECK(lines_of(b) == 3);
    mdd_draw(pass, b, &view, nullptr);
    mdd_advance(b, 0.6F);
    CHECK(lines_of(b) == 1);
    for (int i = 0; i < 100; i++) {
        mdd_draw(pass, b, &view, nullptr);
        mdd_advance(b, 1000);
    }
    CHECK(lines_of(b) == 1);
    mdd_buffer_destroy(b);
}

void host_state() {
    fake.on = {{0x0B71, false}, {0x0B44, true}, {0x0BE2, false}};
    fake.depth_func = 0x0207;
    fake.polygon_mode = 0x1B01;
    fake.depth_writes = 1;
    fake.array = 8;
    fake.program = 9;
}
void check_host_state() {
    CHECK(!fake.on[0x0B71] && fake.on[0x0B44] && !fake.on[0x0BE2] && fake.depth_func == 0x0207);
    CHECK(fake.polygon_mode == 0x1B01 && fake.depth_writes == 1 && fake.array == 8 && fake.program == 9);
    CHECK(fake.blend[0] == 1 && fake.blend[1] == 0 && fake.blend[2] == 1 && fake.blend[3] == 0);
    CHECK(fake.offset[0] == 0 && fake.offset[1] == 0 && fake.bound[0x8892] == 0);
}

void test_one_draw(mdd_pass* pass) {
    mdd_buffer* b = mdd_buffer_create();
    const mdd_view view = view_at(0, 0, 0);
    host_state();
    fake.uploads = fake.line_draws = fake.line_instances = 0;
    CHECK(mdd_draw(pass, b, &view, nullptr) == 0 && fake.uploads == 0 && fake.line_draws == 0);  // nothing to show

    const double p[6] = {0, 0, 0, 1, 1, 1}, nowhere[6] = {0, 0, 0, std::nan(""), 0, 0};
    for (int i = 0; i < 100; i++) {
        mdd_style s = style(0, i % 2 == 0 ? MDD_THROUGH : 0, static_cast<float>(1 + i % 3));
        s.color[0] = static_cast<float>(i) / 255.0F;
        mdd_box(b, p, p + 3, &s);
    }
    const mdd_style s = style();
    CHECK(mdd_lines(b, nowhere, 1, &s) == MDD_OK);
    CHECK(mdd_draw(pass, b, &view, nullptr) == 1);
    CHECK(fake.uploads == 1 && fake.line_draws == 1 && fake.line_instances == 1200);
    CHECK(fake.blended && !fake.wrote_depth);
    CHECK(fake.lines[12].color[0] == 1 && fake.lines[12].color[1] == 128 && fake.lines[12].color[3] == 255);
    CHECK(fake.lines[0].width == -1 && fake.lines[12].width == 2 && fake.lines[24].width == -3);
    check_host_state();
    mdd_buffer_destroy(b);
}

void test_models(mdd_pass* pass) {
    const mmd_pass_desc desc{"v", "f", "v", "f"};
    mmd_pass* models = mmd_pass_create(&desc);
    CHECK(models != nullptr);
    mmd_mesh* mesh = mmd_mesh_create(0);
    const std::vector<float> positions(9);
    const int32_t indices[] = {0, 1, 2};
    mmd_mesh_positions(mesh, positions.data(), 0, 3, 3);
    mmd_mesh_indices(mesh, indices, 3);
    const mmd_face face{0, 0, 0, 3, 1};
    mmd_plan* plan = mmd_plan_create(&face, 1, 1, 3, nullptr);

    mdd_buffer* b = mdd_buffer_create();
    const double origin[3] = {1000, 0, 0};
    mdd_style tested = style(), through = style(0, MDD_THROUGH);
    const mdd_style lasting = style(1);
    {
        std::vector<float> joints(16);
        float base[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 5, 6, 7, 1};
        mmd_draw d{};
        d.mesh = mesh;
        d.plan = plan;
        d.instances = 1;
        d.joints = joints.data();
        d.joint_count = 1;
        d.model = base;
        CHECK(mdd_model(b, &d, origin, &tested) == MDD_OK && mdd_model(b, &d, origin, &through) == MDD_OK);
        CHECK(mdd_model(b, &d, origin, &lasting) == MDD_ERR_ARG);
        d.joints = nullptr;
        CHECK(mdd_model(b, &d, origin, &tested) == MDD_ERR_ARG);
        std::fill(std::begin(base), std::end(base), -1.0F);  // the buffer has its own copy
    }
    int32_t lines = -1, waiting = -1;
    CHECK(mdd_count(b, &lines, &waiting) == MDD_OK && lines == 0 && waiting == 2);
    const mdd_view view = view_at(900, 0, 0);
    host_state();
    fake.model_draws = fake.line_draws = 0;
    CHECK(mdd_draw(pass, b, &view, nullptr) == 0);  // no pass to draw models with
    CHECK(mdd_draw(pass, b, &view, models) == 2 && fake.model_draws == 2 && fake.line_draws == 0);
    CHECK((fake.tested == std::vector<bool>{true, false}));
    const std::vector<float>& place = fake.places[location("model")];
    CHECK(place.size() == 16 && place[12] == 105 && place[13] == 6 && place[14] == 7);
    check_host_state();
    CHECK(mdd_draw(pass, b, &view, models) == 2);  // the other view of the frame
    mdd_advance(b, 0);
    CHECK(mdd_draw(pass, b, &view, models) == 0);
    mdd_buffer_destroy(b);
    mmd_plan_destroy(plan);
    mmd_mesh_destroy(mesh);
    mmd_pass_destroy(models);
}

}  // namespace

int main() {
    CHECK(mdd_abi_version() == MDD_ABI_VERSION);
    test_refusals();
    test_threads();
    CHECK(mdd_pass_create("v", "f") == nullptr && std::strstr(mdd_last_error(), "GL") != nullptr);
    CHECK(cx_gl_load(&fake_proc) == 0);
    mgs_guard(1);
    mdd_pass* pass = mdd_pass_create("v", "f");
    CHECK(pass != nullptr && mdd_pass_create(nullptr, "f") == nullptr);
    test_shapes(pass);
    test_lifetimes(pass);
    test_one_draw(pass);
    test_models(pass);
    mdd_pass_destroy(pass);
    const std::string left = mgs_report();
    if (!left.empty()) std::fprintf(stderr, "left changed: %s\n", left.c_str());
    CHECK(left.empty() && mgs_checked() > 0);
    if (failures == 0) std::puts("debug_draw_test: ok");
    return failures == 0 ? 0 : 1;
}
