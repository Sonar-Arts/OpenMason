// Mason lights (mlt_*, OpenMason #131): selection, the block's packing, the sun-cascade schedule,
// the bounce volumes and the point-shadow plan, all without a GL context. The selection is checked
// against a reference written like the Java it replaced (Stonebreak's NearestLightSources insertion
// list + DynamicLights' tier walk); the GLSL block layout against the engine file.
// Plain CHECKs.

#include "mason/lights.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <random>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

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

int32_t int_bits(float f) {
    int32_t i;
    std::memcpy(&i, &f, sizeof(i));
    return i;
}

void test_handshake() {
    CHECK(mlt_abi_version() == MLT_ABI_VERSION);
    CHECK(std::strcmp(mlt_last_error(), "") == 0);
    CHECK(sizeof(mlt_candidate) == 56);
    CHECK(sizeof(mlt_selection) == 16);
    CHECK(sizeof(mlt_light) == 56);
    CHECK(sizeof(mlt_lights_frame) == 40);
    CHECK(sizeof(mlt_published) == 8);
    CHECK(sizeof(mlt_pshadow_settings) == 32);
    CHECK(sizeof(mlt_pshadow_cube) == 32);
    CHECK(sizeof(mlt_pshadow_caster) == 32);
    CHECK(sizeof(mlt_select_settings) == 16);
}

void test_pulse() {
    CHECK(mlt_light_pulse(0.0f, 1.2f) == 0.0f);
    CHECK(mlt_light_pulse(0.6f, 1.2f) == 1.0f);
    CHECK(mlt_light_pulse(0.3f, 1.2f) == 0.5f);
    CHECK(mlt_light_pulse(1.2f + 0.3f, 1.2f) == mlt_light_pulse(1.5f, 1.2f));
    CHECK_NEAR(mlt_light_intensity(0.6f, 1.2f, 0.8f), 1.0f, 0.0);
    CHECK_NEAR(mlt_light_intensity(0.0f, 1.2f, 0.8f), 0.8f, 0.0);
    // The Java formula, step by step.
    float elapsed = 7.37f, period = 2.3f;
    float t = elapsed / period;
    t -= static_cast<float>(std::floor(static_cast<double>(t)));
    float tri = t < 0.5f ? t * 2.0f : 2.0f - t * 2.0f;
    CHECK(mlt_light_pulse(elapsed, period) == tri * tri * (3.0f - 2.0f * tri));
}

// ---- the selection, as the Java did it ---------------------------------------------------------

struct Ref {
    int32_t limit = 0;
    std::vector<int32_t> index;
    std::vector<float> distance;
    const std::vector<mlt_candidate>* all = nullptr;

    bool before(int32_t c, float d, int32_t at) const {
        if (d != distance[static_cast<size_t>(at)]) return d < distance[static_cast<size_t>(at)];
        const mlt_candidate& a = (*all)[static_cast<size_t>(c)];
        const mlt_candidate& b = (*all)[static_cast<size_t>(index[static_cast<size_t>(at)])];
        if (a.tie_class != b.tie_class) return a.tie_class < b.tie_class;
        if (a.tie[0] != b.tie[0]) return a.tie[0] < b.tie[0];
        if (a.tie[1] != b.tie[1]) return a.tie[1] < b.tie[1];
        return a.tie[2] < b.tie[2];
    }

    // NearestLightSources.insert.
    void offer(int32_t c, float d) {
        int32_t size = static_cast<int32_t>(index.size());
        int32_t at = size;
        while (at > 0 && before(c, d, at - 1)) at--;
        if (at >= limit) return;
        index.insert(index.begin() + at, c);
        distance.insert(distance.begin() + at, d);
        if (static_cast<int32_t>(index.size()) > limit) {
            index.pop_back();
            distance.pop_back();
        }
    }
};

std::vector<mlt_selection> reference_select(const mlt_select_settings& s, const double eye[3], int32_t reserved,
                                            const std::vector<mlt_candidate>& candidates) {
    Ref ref;
    ref.all = &candidates;
    int32_t near_limit = s.near_capacity - reserved;
    ref.limit = near_limit + s.far_capacity;
    float reach_sq = s.local_reach * s.local_reach;
    for (size_t i = 0; i < candidates.size(); i++) {
        const mlt_candidate& c = candidates[i];
        double dx = c.position[0] - eye[0], dy = c.position[1] - eye[1], dz = c.position[2] - eye[2];
        float d = static_cast<float>(dx * dx + dy * dy + dz * dz);
        if ((c.flags & MLT_CANDIDATE_LOCAL) != 0 && !(d <= reach_sq)) continue;
        ref.offer(static_cast<int32_t>(i), d);
    }
    std::vector<mlt_selection> out;
    int32_t far = 0;
    for (size_t i = 0; i < ref.index.size(); i++) {
        bool near = static_cast<int32_t>(i) < near_limit && ref.distance[i] <= reach_sq;
        if (!near && far == s.far_capacity) break;
        if (!near) far++;
        out.push_back(mlt_selection{ref.index[i], near ? 1 : 0, ref.distance[i], 0});
    }
    return out;
}

void test_select_rules() {
    mlt_select_settings s{};
    CHECK(mlt_select_settings_default(&s) == MLT_OK);
    CHECK(s.near_capacity == 16 && s.far_capacity == MLT_MAX_FAR && s.local_reach == 64.0f);
    s.near_capacity = 2;
    s.far_capacity = 2;
    s.local_reach = 10.0f;
    const double eye[3] = {0.5, 0.5, 0.5};
    std::vector<mlt_candidate> c(6);
    auto put = [&](int i, double x, int tie_class, int64_t t0, uint32_t flags) {
        c[static_cast<size_t>(i)] = mlt_candidate{{x + 0.5, 0.5, 0.5}, {t0, 0, 0}, tie_class, flags};
    };
    put(0, 3, 0, 3, 0);                   // d 9
    put(1, -3, 0, -3, 0);                 // d 9, tie: lower x first
    put(2, 3, 1, 0, MLT_CANDIDATE_LOCAL); // d 9, a carried light: after blocks
    put(3, 50, 0, 50, 0);                 // far
    put(4, 60, 1, 0, MLT_CANDIDATE_LOCAL);// carried beyond reach: dropped
    put(5, 1, 0, 1, 0);                   // d 1
    mlt_selection out[8];
    int32_t n = -1;
    CHECK(mlt_select(&s, eye, 0, c.data(), 6, out, 8, &n) == MLT_OK);
    CHECK(n == 4);
    CHECK(out[0].candidate == 5 && out[0].near == 1);
    CHECK(out[1].candidate == 1 && out[1].near == 1);
    // Index 2 is past the near limit although within reach: far.
    CHECK(out[2].candidate == 0 && out[2].near == 0);
    CHECK(out[3].candidate == 2 && out[3].near == 0);
    // A reserved slot moves the cut.
    CHECK(mlt_select(&s, eye, 1, c.data(), 6, out, 8, &n) == MLT_OK);
    CHECK(n == 3);
    CHECK(out[0].candidate == 5 && out[0].near == 1);
    CHECK(out[1].candidate == 1 && out[1].near == 0);
    CHECK(out[2].candidate == 0 && out[2].near == 0);
    // Errors.
    CHECK(mlt_select(&s, eye, 3, c.data(), 6, out, 8, &n) == MLT_ERR_ARG);
    CHECK(mlt_select(nullptr, eye, 0, c.data(), 6, out, 8, &n) == MLT_ERR_ARG);
    CHECK(std::strlen(mlt_last_error()) > 0);
}

void test_select_matches_reference() {
    std::mt19937_64 rng(131);
    std::uniform_real_distribution<double> coord(-120.0, 120.0);
    std::uniform_int_distribution<int> small(-40, 40);
    for (int round = 0; round < 400; round++) {
        mlt_select_settings s{};
        mlt_select_settings_default(&s);
        s.near_capacity = 1 + static_cast<int32_t>(rng() % 16);
        s.far_capacity = static_cast<int32_t>(rng() % 65);
        int32_t reserved = static_cast<int32_t>(rng() % static_cast<uint64_t>(s.near_capacity + 1));
        const double eye[3] = {coord(rng) * 0.1 + 1e6, coord(rng) * 0.1, coord(rng) * 0.1 - 3e5};
        int count = static_cast<int>(rng() % 300);
        std::vector<mlt_candidate> c(static_cast<size_t>(count));
        for (int i = 0; i < count; i++) {
            mlt_candidate& k = c[static_cast<size_t>(i)];
            if (rng() % 4 == 0) {  // a carried light at an arbitrary point
                k.position[0] = eye[0] + coord(rng);
                k.position[1] = eye[1] + coord(rng) * 0.3;
                k.position[2] = eye[2] + coord(rng);
                k.tie_class = 1;
                k.tie[0] = static_cast<int64_t>(rng() % 1000) - 500;
                k.flags = MLT_CANDIDATE_LOCAL;
            } else {  // a block on the lattice (many exact ties)
                int64_t x = static_cast<int64_t>(std::floor(eye[0])) + small(rng);
                int64_t y = static_cast<int64_t>(std::floor(eye[1])) + small(rng) / 4;
                int64_t z = static_cast<int64_t>(std::floor(eye[2])) + small(rng);
                k.position[0] = static_cast<double>(x) + 0.5;
                k.position[1] = static_cast<double>(y) + 0.5;
                k.position[2] = static_cast<double>(z) + 0.5;
                k.tie_class = 0;
                k.tie[0] = x;
                k.tie[1] = y;
                k.tie[2] = z;
            }
        }
        std::vector<mlt_selection> expected = reference_select(s, eye, reserved, c);
        std::vector<mlt_selection> got(200);
        int32_t n = 0;
        CHECK(mlt_select(&s, eye, reserved, c.data(), count, got.data(), 200, &n) == MLT_OK);
        CHECK(n == static_cast<int32_t>(expected.size()));
        for (int32_t i = 0; i < std::min(n, static_cast<int32_t>(expected.size())); i++) {
            CHECK(got[static_cast<size_t>(i)].candidate == expected[static_cast<size_t>(i)].candidate);
            CHECK(got[static_cast<size_t>(i)].near == expected[static_cast<size_t>(i)].near);
            CHECK(got[static_cast<size_t>(i)].distance_sq == expected[static_cast<size_t>(i)].distance_sq);
        }
        if (failures > 20) return;
    }
}

// ---- the block ----------------------------------------------------------------------------------

mlt_lights_frame frame_at(int64_t ox, int64_t oy, int64_t oz) {
    mlt_lights_frame f{};
    f.origin[0] = ox;
    f.origin[1] = oy;
    f.origin[2] = oz;
    f.radius = 9.5f;
    f.soft_cap = 0.95f;
    f.night_ambient = 0.3f;
    f.day_ambient = 1.0f;
    return f;
}

mlt_light light_at(double x, double y, double z, int far) {
    mlt_light l{};
    l.position[0] = x;
    l.position[1] = y;
    l.position[2] = z;
    l.color[0] = 1.0f;
    l.color[1] = 0.72f;
    l.color[2] = 0.38f;
    l.peak = 1.05f;
    l.period = 1.2f;
    l.floor_ = 0.8f;
    l.elapsed = 0.45f;
    l.far = far;
    return l;
}

void test_pack() {
    std::vector<float> block(MLT_BLOCK_FLOATS);
    const int64_t ox = 1LL << 40, oy = -64, oz = -(1LL << 38);
    mlt_lights_frame f = frame_at(ox, oy, oz);
    std::vector<mlt_light> lights;
    lights.push_back(light_at(static_cast<double>(ox) + 3.25, -60.5, static_cast<double>(oz) - 1.75, 0));
    lights.push_back(light_at(static_cast<double>(ox) - 100.0, 10.0, static_cast<double>(oz), 1));
    lights.push_back(light_at(static_cast<double>(ox) + 1.0, -63.0, static_cast<double>(oz) + 2.0, 0));
    std::vector<mlt_published> pub(lights.size());
    CHECK(mlt_lights_pack(&f, lights.data(), 3, 1, 0, block.data(), pub.data()) == MLT_OK);
    // Header (ints).
    CHECK(int_bits(block[0]) == 2);
    CHECK(int_bits(block[1]) == 1);
    CHECK(int_bits(block[2]) == 1);
    CHECK(int_bits(block[3]) == 0);
    CHECK(block[4] == 0.95f && block[5] == 0.3f && block[6] == 1.0f && block[7] == 1.0f / 19.0f);
    // Near light 0: exact render position at 2^40.
    const float* p0 = block.data() + 2 * 4;
    CHECK(p0[0] == 3.25f && p0[1] == 3.5f && p0[2] == -1.75f && p0[3] == 9.5f);
    const float* c0 = block.data() + (2 + 16) * 4;
    float k = 1.05f * mlt_light_intensity(0.45f, 1.2f, 0.8f);
    CHECK(c0[0] == 1.0f * k && c0[1] == 0.72f * k && c0[2] == 0.38f * k && c0[3] == 0.0f);
    const float* c1 = block.data() + (2 + 16 + 1) * 4;
    CHECK(c1[3] == 1.0f);  // slot 1
    // Far light 0.
    const float* fp = block.data() + (2 + 32) * 4;
    CHECK(fp[0] == -100.0f && fp[1] == 74.0f && fp[2] == 0.0f && fp[3] == 9.5f);
    const float* fc = block.data() + (2 + 32 + MLT_MAX_FAR) * 4;
    CHECK(fc[3] == 0.0f && fc[0] == 1.0f * k);
    CHECK(pub[0].slot == 0 && pub[1].slot == -1 && pub[2].slot == 1);
    CHECK(pub[0].pulse == mlt_light_pulse(0.45f, 1.2f));
    // Overflow: the 17th near light is dropped.
    std::vector<mlt_light> many(17, light_at(static_cast<double>(ox), 0.0, static_cast<double>(oz), 0));
    std::vector<mlt_published> mp(17);
    CHECK(mlt_lights_pack(&f, many.data(), 17, 0, 0, block.data(), mp.data()) == MLT_OK);
    CHECK(int_bits(block[0]) == 16);
    CHECK(mp[15].slot == 15 && mp[16].slot == -1);
    // Errors.
    mlt_light bad = light_at(0, 0, 0, 0);
    bad.period = 0.0f;
    CHECK(mlt_lights_pack(&f, &bad, 1, 0, 0, block.data(), nullptr) == MLT_ERR_ARG);
    mlt_lights_frame bad_frame = f;
    bad_frame.day_ambient = 0.2f;
    CHECK(mlt_lights_pack(&bad_frame, lights.data(), 1, 0, 0, block.data(), nullptr) == MLT_ERR_ARG);
}

// far_lights.glsl's walk over the packed block: the far lights within reach of p, as it meets them.
std::vector<int> lights_reaching(const std::vector<float>& block, const float p[3]) {
    const int cells = 2 + 32 + 2 * MLT_MAX_FAR, index = cells + MLT_FAR_GRID_CELLS / 4;
    const int size[3] = {MLT_FAR_GRID_X, MLT_FAR_GRID_Y, MLT_FAR_GRID_Z};
    int corner[3];
    for (int a = 0; a < 3; a++) corner[a] = static_cast<int>(std::floor(p[a] * block[7] - 0.5f));
    std::vector<int> met;
    for (int c = 0; c < 8; c++) {
        const int step[3] = {c & 1, (c >> 1) & 1, c >> 2};
        int g[3];
        for (int a = 0; a < 3; a++) g[a] = (corner[a] + step[a]) & (size[a] - 1);
        int cell = g[0] + MLT_FAR_GRID_X * (g[2] + MLT_FAR_GRID_Z * g[1]);
        int run = int_bits(block[static_cast<size_t>(cells * 4 + cell)]);
        for (int k = run >> 16; k < (run >> 16) + (run & 0xFFFF); k++) {
            int i = int_bits(block[static_cast<size_t>(index * 4 + k)]);
            const float* l = block.data() + (2 + 32 + i) * 4;
            float dx = l[0] - p[0], dy = l[1] - p[1], dz = l[2] - p[2];
            if (dx * dx + dy * dy + dz * dz < l[3] * l[3]) met.push_back(i);
        }
    }
    std::sort(met.begin(), met.end());
    return met;
}

// The grid finds exactly the far lights that reach a point, each once: dense and sparse layouts, across
// the wrap and on both sides of the origin; a full far tier, and one light past it.
void test_far_grid() {
    std::mt19937 rng(1024);
    std::vector<float> block(MLT_BLOCK_FLOATS);
    const mlt_lights_frame f = frame_at(0, 0, 0);
    size_t met = 0;
    for (float extent : {15.0f, 80.0f, 400.0f, 3000.0f}) {
        std::uniform_real_distribution<float> across(-extent, extent), up(-60.0f, 60.0f);
        for (int count : {1, 40, MLT_MAX_FAR + 1}) {
            std::vector<mlt_light> lights;
            for (int i = 0; i < count; i++) lights.push_back(light_at(across(rng), up(rng), across(rng), 1));
            CHECK(mlt_lights_pack(&f, lights.data(), count, 0, 0, block.data(), nullptr) == MLT_OK);
            const int packed = std::min(count, MLT_MAX_FAR);
            CHECK(int_bits(block[1]) == packed);
            for (int s = 0; s < 500; s++) {
                const float* near = block.data() + (2 + 32 + static_cast<int>(rng() % static_cast<unsigned>(packed))) * 4;
                std::uniform_real_distribution<float> off(-12.0f, 12.0f);
                const float p[3] = {near[0] + off(rng), near[1] + off(rng), near[2] + off(rng)};
                std::vector<int> expected;
                for (int i = 0; i < packed; i++) {
                    const float* l = block.data() + (2 + 32 + i) * 4;
                    float dx = l[0] - p[0], dy = l[1] - p[1], dz = l[2] - p[2];
                    if (dx * dx + dy * dy + dz * dz < l[3] * l[3]) expected.push_back(i);
                }
                CHECK(lights_reaching(block, p) == expected);
                met += expected.size();
            }
        }
    }
    CHECK(met > 5000);
}

std::string read_file(const std::string& path) {
    std::ifstream in(path);
    std::stringstream s;
    s << in.rdbuf();
    return s.str();
}

void test_glsl_block() {
    std::string block = read_file(std::string(MASON_SHADER_ROOT) + "/lighting/light_block.glsl");
    CHECK(!block.empty());
    CHECK(block.find("#define MAX_POINT_LIGHTS " + std::to_string(MLT_MAX_NEAR) + "\n") != std::string::npos);
    CHECK(block.find("#define MAX_FAR_POINT_LIGHTS " + std::to_string(MLT_MAX_FAR) + "\n") != std::string::npos);
    const std::pair<const char*, int> grid[] = {{"FAR_LIGHT_GRID_X", MLT_FAR_GRID_X},
                                                {"FAR_LIGHT_GRID_Y", MLT_FAR_GRID_Y},
                                                {"FAR_LIGHT_GRID_Z", MLT_FAR_GRID_Z},
                                                {"FAR_LIGHT_CELL_ROWS", MLT_FAR_GRID_CELLS / 4},
                                                {"FAR_LIGHT_INDEX_ROWS", MLT_MAX_FAR / 4}};
    for (const auto& [name, value] : grid)
        CHECK(block.find("#define " + std::string(name) + " " + std::to_string(value) + "\n") != std::string::npos);
    // The members in the packer's row order.
    const char* members[] = {"ivec4 u_pointLightHeader;", "vec4 u_pointLightLook;",
                             "vec4 u_pointLightPos[MAX_POINT_LIGHTS];", "vec4 u_pointLightColor[MAX_POINT_LIGHTS];",
                             "vec4 u_farLightPos[MAX_FAR_POINT_LIGHTS];",
                             "vec4 u_farLightColor[MAX_FAR_POINT_LIGHTS];",
                             "uvec4 u_farLightCells[FAR_LIGHT_CELL_ROWS];",
                             "uvec4 u_farLightIndex[FAR_LIGHT_INDEX_ROWS];"};
    size_t at = block.find("uniform MasonLights {");
    CHECK(at != std::string::npos);
    for (const char* m : members) {
        size_t next = block.find(m, at);
        CHECK(next != std::string::npos);
        if (next == std::string::npos) return;
        at = next;
    }
    std::string indirect = read_file(std::string(MASON_SHADER_ROOT) + "/shadow/indirect_light.glsl");
    CHECK(indirect.find("vec3(11.0)") != std::string::npos);
    CHECK(indirect.find("vec3(92.0, 92.0, 23.0)") != std::string::npos);
    CHECK(MLT_INDIRECT_SIZE * MLT_INDIRECT_GRID == 92);
}

// ---- sun cascades -------------------------------------------------------------------------------

mlt_sun_frame sun_frame(double x) {
    mlt_sun_frame f{};
    f.enabled = 1;
    f.key_direction[0] = 0.3f;
    f.key_direction[1] = 0.8f;
    f.key_direction[2] = 0.2f;
    f.forward[2] = -1.0f;
    f.anchor[0] = x;
    f.radius[0] = 20.0f;
    f.radius[1] = 60.0f;
    f.radius[2] = 180.0f;
    return f;
}

void test_sun() {
    mlt_sun_settings s{};
    CHECK(mlt_sun_settings_default(&s) == MLT_OK);
    mlt_sun* sun = mlt_sun_create(&s);
    CHECK(sun != nullptr);
    mlt_sun_plan p{};
    mlt_sun_frame still{};
    // First frame: everything.
    CHECK(mlt_sun_schedule(sun, &(still = sun_frame(0)), &p) == MLT_OK);
    CHECK(p.active == 1 && p.full == 1 && p.update[0] && p.update[1] && p.update[2]);
    CHECK(p.fade == 1.0f);
    // Frames 1, 2, 3: staggered (interval 1/2/4, phase 0/1/2), standing still.
    const int expect[3][3] = {{1, 1, 0}, {1, 0, 1}, {1, 1, 0}};
    for (int frame = 0; frame < 3; frame++) {
        CHECK(mlt_sun_schedule(sun, &(still = sun_frame(0)), &p) == MLT_OK);
        CHECK(p.full == 0);
        for (int c = 0; c < 3; c++) CHECK(p.update[c] == expect[frame][c]);
    }
    // Frame 4: a 2-block move refreshes cascade 1 early (radius 60 * 0.05 = 3 > 2: no; cascade 0
    // updates anyway) - so move 4 blocks: cascade 1 (3) yes, cascade 2 (9) no.
    CHECK(mlt_sun_schedule(sun, &(still = sun_frame(4.0)), &p) == MLT_OK);
    CHECK(p.update[0] == 1 && p.update[1] == 1 && p.update[2] == 0);
    // Off, then on: full.
    mlt_sun_frame off = sun_frame(4.0);
    off.enabled = 0;
    CHECK(mlt_sun_schedule(sun, &off, &p) == MLT_OK);
    CHECK(p.active == 0);
    CHECK(mlt_sun_schedule(sun, &(still = sun_frame(4.0)), &p) == MLT_OK);
    CHECK(p.full == 1);
    // Low sun fades; below the start nothing draws.
    mlt_sun_frame low = sun_frame(4.0);
    low.key_direction[1] = 0.07f;
    CHECK(mlt_sun_schedule(sun, &low, &p) == MLT_OK);
    CHECK(p.active == 1);
    CHECK_NEAR(p.fade, (0.07f - 0.02f) / 0.10f, 1e-7);
    low.key_direction[1] = 0.01f;
    CHECK(mlt_sun_schedule(sun, &low, &p) == MLT_OK);
    CHECK(p.active == 0);
    // A key-light jump: full.
    CHECK(mlt_sun_schedule(sun, &(still = sun_frame(4.0)), &p) == MLT_OK);
    CHECK(mlt_sun_schedule(sun, &(still = sun_frame(4.0)), &p) == MLT_OK);
    CHECK(p.full == 0);
    mlt_sun_frame jump = sun_frame(4.0);
    jump.key_direction[0] = -0.3f;
    CHECK(mlt_sun_schedule(sun, &jump, &p) == MLT_OK);
    CHECK(p.full == 1);
    mlt_sun_invalidate(sun);
    CHECK(mlt_sun_schedule(sun, &jump, &p) == MLT_OK);
    CHECK(p.full == 1);
    mlt_sun_destroy(sun);
    s.phase[1] = 2;
    CHECK(mlt_sun_create(&s) == nullptr);
}

// Frames recorded from the Java fit (CascadeCalculator, #219): 24 walks of 9 frames with the staggered schedule, at every map
// size, at origins up to 2^40, with a turned (shaken) view and a light at the zenith. Every output bit for bit.
struct Reader {
    std::string bytes;
    size_t at = 0;
    template <class T> T next() {
        T v{};
        if (at + sizeof(T) <= bytes.size()) std::memcpy(&v, bytes.data() + at, sizeof(T));
        at += sizeof(T);
        return v;
    }
};

mlt_sun_cover test_cover() {
    mlt_sun_cover c{};
    for (int i = 0; i < 4; i++) c.view[i * 5] = 1.0f;
    c.projection[0] = 1.0f;
    c.projection[5] = 1.7f;
    c.split_far[0] = 12.0f;
    c.split_far[1] = 34.0f;
    c.split_far[2] = 100.0f;
    c.near_distance = 0.3f;
    c.caster_backup = 64.0f;
    c.resolution = 2048;
    return c;
}

void test_sun_fit() {
    CHECK(sizeof(mlt_sun_cover) == 184);
    CHECK(sizeof(mlt_cascade) == 96);
    std::ifstream file(MASON_LIGHT_FIXTURES "/sun_fit.bin", std::ios::binary);
    std::stringstream text;
    text << file.rdbuf();
    Reader in{text.str()};
    CHECK(in.next<int32_t>() == 0x4E555331);
    int32_t walks = in.next<int32_t>(), frames = in.next<int32_t>();
    CHECK(walks == 24 && frames == 9);
    mlt_sun_settings s{};
    CHECK(mlt_sun_settings_default(&s) == MLT_OK);
    int64_t different = 0;
    for (int32_t w = 0; w < walks; w++) {
        mlt_sun* sun = mlt_sun_create(&s);
        mlt_sun_cover c = test_cover();
        c.resolution = in.next<int32_t>();
        c.caster_backup = in.next<float>();
        for (int i = 0; i < 3; i++) c.split_far[i] = in.next<float>();
        mlt_cascade got[3]{};
        CHECK(mlt_sun_fit(sun, &c, got) == MLT_ERR_STATE);
        for (int32_t f = 0; f < frames; f++) {
            mlt_sun_frame frame{};
            frame.enabled = 1;
            for (float& v : frame.key_direction) v = in.next<float>();
            for (float& v : frame.forward) v = in.next<float>();
            for (double& v : frame.anchor) v = in.next<double>();
            for (int64_t& v : c.origin) v = in.next<int64_t>();
            for (float& v : c.view) v = in.next<float>();
            for (float& v : c.projection) v = in.next<float>();
            for (int i = 0; i < 3; i++) frame.radius[i] = got[i].radius;
            mlt_sun_plan plan{};
            CHECK(mlt_sun_schedule(sun, &frame, &plan) == MLT_OK);
            CHECK(in.next<int32_t>() == (plan.update[0] | plan.update[1] << 1 | plan.update[2] << 2));
            CHECK(mlt_sun_fit(sun, &c, got) == MLT_OK);
            for (const mlt_cascade& g : got) {
                float flat[22];
                std::memcpy(flat, g.light_view_proj, sizeof(g.light_view_proj));
                std::memcpy(flat + 16, g.center, sizeof(g.center));
                flat[19] = g.radius;
                flat[20] = g.split_far;
                flat[21] = g.texel;
                for (float v : flat) {
                    float expected = in.next<float>();
                    // Zeros of either sign are the same matrix.
                    if (int_bits(v) != int_bits(expected) && !(v == 0.0f && expected == 0.0f)) {
                        if (different++ < 5) std::fprintf(stderr, "walk %d frame %d: %.9g, Java had %.9g\n", w, f, static_cast<double>(v), static_cast<double>(expected));
                    }
                }
            }
        }
        mlt_sun_destroy(sun);
    }
    CHECK(different == 0);
    CHECK(in.at == in.bytes.size());

    // What the fit is for, at 2^40 blocks: the corners of a slice lie in its volume, and a fixed point moves by whole texels.
    mlt_sun* sun = mlt_sun_create(&s);
    mlt_sun_cover c = test_cover();
    const int64_t far_out = int64_t{1} << 40;
    double first[2] = {0.0, 0.0};
    for (int step = 0; step < 200; step++) {
        double x = 3.0 + step * 0.83;  // crosses two 64-block steps of the origin
        c.origin[0] = far_out + static_cast<int64_t>(x) / 64 * 64;
        c.view[12] = -static_cast<float>(x - static_cast<double>(static_cast<int64_t>(x) / 64 * 64));
        mlt_sun_frame frame = sun_frame(static_cast<double>(far_out) + x);
        mlt_sun_plan plan{};
        mlt_cascade got[3]{};
        CHECK(mlt_sun_schedule(sun, &frame, &plan) == MLT_OK);
        CHECK(mlt_sun_fit(sun, &c, got) == MLT_OK);
        const float* m = got[0].light_view_proj;
        for (int corner = 0; corner < 4; corner++) {
            float half_h = c.split_far[0] / c.projection[5], half_w = c.split_far[0] / c.projection[0];
            float p[3] = {(corner & 1 ? half_w : -half_w) - c.view[12], corner & 2 ? half_h : -half_h, -c.split_far[0]};
            for (int i = 0; i < 3; i++) CHECK(std::fabs(m[i] * p[0] + m[4 + i] * p[1] + m[8 + i] * p[2] + m[12 + i]) <= 1.002f);
        }
        float point = static_cast<float>(static_cast<double>(far_out - c.origin[0]) + 80.0);
        for (int i = 0; i < 2; i++) {
            double texels = static_cast<double>(m[i] * point + m[12 + i]) * 0.5 * c.resolution;
            if (step == 0) first[i] = texels;
            double moved = texels - first[i];
            CHECK_NEAR(moved, std::nearbyint(moved), 0.02);
        }
    }
    mlt_sun_cover wrong = c;
    mlt_cascade got[3]{};
    wrong.split_far[1] = wrong.split_far[0];
    CHECK(mlt_sun_fit(sun, &wrong, got) == MLT_ERR_ARG);
    wrong = c;
    wrong.projection[5] = 0.0f;
    CHECK(mlt_sun_fit(sun, &wrong, got) == MLT_ERR_ARG);
    mlt_sun_destroy(sun);
}

// ---- bounce light -------------------------------------------------------------------------------

constexpr int kS = MLT_INDIRECT_SIZE;

void test_indirect_volume() {
    std::vector<uint8_t> cells(static_cast<size_t>(kS) * kS * kS, MLT_CELL_OPEN);
    // A floor at y = 8.
    for (int z = 0; z < kS; z++)
        for (int x = 0; x < kS; x++) cells[static_cast<size_t>((z * kS + 8) * kS + x)] = MLT_CELL_SOLID;
    std::vector<float> light(cells.size());
    const float source[3] = {11.5f, 11.5f, 11.5f};
    CHECK(mlt_indirect_rebuild(kS, cells.data(), source, 9.5f, light.data()) == MLT_OK);
    float above = light[static_cast<size_t>((11 * kS + 9) * kS + 11)];
    float below = light[static_cast<size_t>((11 * kS + 7) * kS + 11)];
    CHECK(above > 0.0f);
    CHECK(below == 0.0f);  // the floor blocks it
    // A source inside a solid lights nothing; unknown cells reflect nothing.
    const float buried[3] = {11.5f, 8.5f, 11.5f};
    CHECK(mlt_indirect_rebuild(kS, cells.data(), buried, 9.5f, light.data()) == MLT_OK);
    CHECK(*std::max_element(light.begin(), light.end()) == 0.0f);
    for (auto& c : cells)
        if (c == MLT_CELL_SOLID) c = MLT_CELL_UNKNOWN;
    CHECK(mlt_indirect_rebuild(kS, cells.data(), source, 9.5f, light.data()) == MLT_OK);
    CHECK(*std::max_element(light.begin(), light.end()) == 0.0f);
}

void test_indirect_schedule() {
    mlt_indirect* ind = mlt_indirect_create(16);
    CHECK(ind != nullptr);
    std::vector<uint8_t> cells(static_cast<size_t>(kS) * kS * kS, MLT_CELL_OPEN);
    for (int x = 0; x < kS; x++) cells[static_cast<size_t>((11 * kS + 5) * kS + x)] = MLT_CELL_SOLID;
    int32_t origin[3] = {};
    const float at[3] = {100.3f, 64.6f, -20.1f};
    CHECK(mlt_indirect_submit(ind, 0, cells.data(), 9.5f) == MLT_ERR_STATE);
    CHECK(mlt_indirect_check(ind, 0, at, 7, origin) == 1);
    CHECK(origin[0] == 89 && origin[1] == 53 && origin[2] == -32);
    CHECK(mlt_indirect_submit(ind, 0, cells.data(), 9.5f) == 1);
    CHECK(mlt_indirect_rebuilds(ind) == 1);
    // Same quarter cell and revision: nothing to do.
    const float nudged[3] = {100.4f, 64.7f, -20.05f};
    CHECK(mlt_indirect_check(ind, 0, nudged, 7, origin) == 0);
    // A new revision with the same cells: read, but no rebuild.
    CHECK(mlt_indirect_check(ind, 0, nudged, 8, origin) == 1);
    CHECK(mlt_indirect_submit(ind, 0, cells.data(), 9.5f) == 0);
    // A changed cell: rebuild.
    CHECK(mlt_indirect_check(ind, 0, nudged, 9, origin) == 1);
    cells[0] = MLT_CELL_UNKNOWN;
    CHECK(mlt_indirect_submit(ind, 0, cells.data(), 9.5f) == 1);
    // Moved a quarter block: rebuild with the same cells.
    const float moved[3] = {100.55f, 64.7f, -20.05f};
    CHECK(mlt_indirect_check(ind, 0, moved, 9, origin) == 1);
    CHECK(mlt_indirect_submit(ind, 0, cells.data(), 9.5f) == 1);
    CHECK(mlt_indirect_rebuilds(ind) == 3);
    // The kept volume equals a one-shot rebuild from the quarter cell's centre.
    std::vector<float> kept(cells.size()), fresh(cells.size());
    CHECK(mlt_indirect_volume(ind, 0, kept.data()) == MLT_OK);
    const float local[3] = {(402.0f + 0.5f) / 4.0f - 89.0f, (258.0f + 0.5f) / 4.0f - 53.0f,
                            (-81.0f + 0.5f) / 4.0f + 32.0f};
    CHECK(mlt_indirect_rebuild(kS, cells.data(), local, 9.5f, fresh.data()) == MLT_OK);
    CHECK(kept == fresh);
    // Retain forgets: the next check of slot 0 asks again even at the same revision.
    CHECK(mlt_indirect_retain(ind, 0) == MLT_OK);
    CHECK(mlt_indirect_volume(ind, 0, kept.data()) == MLT_ERR_STATE);
    CHECK(mlt_indirect_check(ind, 0, moved, 9, origin) == 1);
    CHECK(mlt_indirect_submit(ind, 0, cells.data(), 9.5f) == 1);
    mlt_indirect_destroy(ind);
}

// ---- point shadows ------------------------------------------------------------------------------

void test_pshadow_plan() {
    mlt_pshadow_settings s{};
    CHECK(mlt_pshadow_settings_default(&s) == MLT_OK);
    CHECK(s.capacity == 16 && s.resolution == 256 && s.radius == 9.5f && s.near_plane == 0.05f);
    mlt_pshadow* ps = mlt_pshadow_create(&s);
    CHECK(ps != nullptr);
    const int64_t origin[3] = {1LL << 36, 0, -(1LL << 36)};
    // Cubes (32^3) round a light at render (3, 40, 5): the one holding it, one beside, one far.
    std::vector<mlt_pshadow_cube> cubes = {
        {11, {origin[0], 32, origin[2]}},
        {12, {origin[0] - 32, 32, origin[2]}},
        {13, {origin[0] + 320, 32, origin[2]}},
    };
    std::vector<mlt_pshadow_caster> casters = {
        {{static_cast<double>(origin[0]) + 6.0, 40.0, static_cast<double>(origin[2]) + 5.0}, 1.0f, 0},   // +X side
        {{static_cast<double>(origin[0]) - 30.0, 40.0, static_cast<double>(origin[2]) + 5.0}, 1.0f, 0},  // out of reach
    };
    const float light[3] = {3.0f, 40.0f, 5.0f};
    CHECK(mlt_pshadow_plan(ps, origin, light, 1, cubes.data(), 3, casters.data(), 2) == MLT_OK);
    mlt_pshadow_view v{};
    CHECK(mlt_pshadow_view_of(ps, 0, 0, &v) == MLT_OK);
    CHECK(v.refresh == 1 && v.layer == 0);
    // +X face: looks along +X with up -Y; the view maps the light to the origin.
    CHECK_NEAR(v.view[12] * 1.0, -(v.view[0] * 3.0f + v.view[4] * 40.0f + v.view[8] * 5.0f), 1e-5);
    float p[4] = {4.0f, 40.0f, 5.0f, 1.0f};  // one block along +X
    float clip[4] = {};
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 4; c++) clip[r] += v.view_projection[c * 4 + r] * p[c];
    CHECK_NEAR(clip[0] / clip[3], 0.0, 1e-6);
    CHECK_NEAR(clip[1] / clip[3], 0.0, 1e-6);
    CHECK(clip[3] > 0.0f);
    // Cube 0 (holding the light) is seen by every face; cube 1 (at -X) only by faces that reach it.
    CHECK(v.cube_count >= 1 && v.cubes[0] == 0);
    for (int i = 0; i < v.cube_count; i++) CHECK(v.cubes[i] != 2);
    CHECK(v.caster_count == 1 && v.casters[0] == 0);
    CHECK(mlt_pshadow_view_of(ps, 0, 1, &v) == MLT_OK);  // -X
    CHECK(v.caster_count == 0);
    bool sees_west = false;
    for (int i = 0; i < v.cube_count; i++) sees_west |= v.cubes[i] == 1;
    CHECK(sees_west);
    // Cached after commit: the same light over the same cubes does not refresh, and plans no cubes.
    CHECK(mlt_pshadow_commit(ps) == MLT_OK);
    CHECK(mlt_pshadow_refreshes(ps) == 6);
    CHECK(mlt_pshadow_plan(ps, origin, light, 1, cubes.data(), 3, casters.data(), 2) == MLT_OK);
    CHECK(mlt_pshadow_view_of(ps, 0, 0, &v) == MLT_OK);
    CHECK(v.refresh == 0 && v.cube_count == 0 && v.caster_count == 1);
    CHECK(mlt_pshadow_commit(ps) == MLT_OK);
    // A far cube's remesh changes nothing; a near one's refreshes.
    cubes[2].identity = 99;
    CHECK(mlt_pshadow_plan(ps, origin, light, 1, cubes.data(), 3, nullptr, 0) == MLT_OK);
    CHECK(mlt_pshadow_view_of(ps, 0, 0, &v) == MLT_OK && v.refresh == 0);
    cubes[1].identity = 100;
    CHECK(mlt_pshadow_plan(ps, origin, light, 1, cubes.data(), 3, nullptr, 0) == MLT_OK);
    CHECK(mlt_pshadow_view_of(ps, 0, 0, &v) == MLT_OK && v.refresh == 1);
    CHECK(mlt_pshadow_commit(ps) == MLT_OK);
    // A moved light refreshes; a dropped slot forgets.
    const float moved[3] = {3.0f, 40.25f, 5.0f};
    CHECK(mlt_pshadow_plan(ps, origin, moved, 1, cubes.data(), 3, nullptr, 0) == MLT_OK);
    CHECK(mlt_pshadow_view_of(ps, 0, 0, &v) == MLT_OK && v.refresh == 1);
    CHECK(mlt_pshadow_commit(ps) == MLT_OK);
    CHECK(mlt_pshadow_plan(ps, origin, moved, 0, cubes.data(), 3, nullptr, 0) == MLT_OK);
    CHECK(mlt_pshadow_plan(ps, origin, moved, 1, cubes.data(), 3, nullptr, 0) == MLT_OK);
    CHECK(mlt_pshadow_view_of(ps, 0, 0, &v) == MLT_OK && v.refresh == 1);
    // GL calls without GL / out of order.
    CHECK(mlt_pshadow_terrain(ps, 0, 0) == MLT_ERR_STATE);
    CHECK(mlt_pshadow_view_of(ps, 1, 0, &v) == MLT_ERR_ARG);
    mlt_pshadow_invalidate(ps);
    mlt_pshadow_destroy(ps);
}

}  // namespace

int main() {
    test_handshake();
    test_pulse();
    test_select_rules();
    test_select_matches_reference();
    test_pack();
    test_far_grid();
    test_glsl_block();
    test_sun();
    test_sun_fit();
    test_indirect_volume();
    test_indirect_schedule();
    test_pshadow_plan();
    if (failures != 0) {
        std::fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    std::printf("lights: ok\n");
    return 0;
}
