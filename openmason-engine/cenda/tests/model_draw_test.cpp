// Mason model drawing (mmd_*, OpenMason #184). Plans, masks and palette remaps without GL; then the draws over a fake GL
// that keeps the pose stream and records what each call covers. What it looks like is ModelRendererGlTest's (Java, a real
// context). Plain CHECKs.

#include "cenda/render.h"
#include "mason/gl_state.h"
#include "mason/model_draw.h"
#include "omformat/zip_archive.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <span>
#include <string>
#include <utility>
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

using Batches = std::vector<std::vector<int32_t>>;  // material, first, count

Batches batches(const mmd_plan* plan, int32_t mask, int32_t part, bool lit) {
    mmd_batch b[64];
    const int32_t n = mmd_plan_batches(plan, mask, part, lit ? 1 : 0, b, 64);
    CHECK(n >= 0 && n <= 64);
    Batches out;
    for (int32_t i = 0; i < n; i++) out.push_back({b[i].material, b[i].first, b[i].count});
    return out;
}

std::vector<int32_t> ranges(const mmd_plan* plan, int32_t mask, const uint64_t* parts = nullptr) {
    int32_t r[64];
    const int32_t n = mmd_plan_ranges(plan, mask, parts, parts != nullptr ? 1 : 0, r, 32);
    CHECK(n >= 0);
    return {r, r + std::max(n, 0) * 2};
}

// ---- plans ----------------------------------------------------------------------------------------

void test_plan() {
    const mmd_face faces[] = {{0, 7, 0, 6, 1}, {0, 7, 6, 3, 1}, {0, 99, 9, 3, 0},  {0, 7, 12, 6, 1},
                              {0, 8, 18, 3, 1}, {2, 8, 21, 3, 1}, {2, 8, 27, 3, 1}, {2, 8, 24, 3, 1}};
    mmd_plan* plan = mmd_plan_create(faces, 8, 3, 30, nullptr);
    CHECK(plan != nullptr && mmd_plan_parts(plan) == 3);
    CHECK((batches(plan, 0, 0, true) == Batches{{7, 0, 9}, {7, 12, 6}, {8, 18, 3}}));
    CHECK((batches(plan, 0, 0, false) == Batches{{0, 0, 21}}));  // the face without a picture is there
    CHECK(batches(plan, 0, 1, true).empty() && batches(plan, 0, 9, true).empty() && batches(plan, 0, -1, false).empty());
    CHECK((batches(plan, 0, 2, true) == Batches{{8, 21, 3}, {8, 27, 3}, {8, 24, 3}}));  // authored order
    int32_t materials[4];
    CHECK(mmd_plan_materials(plan, materials, 4) == 2 && materials[0] == 7 && materials[1] == 8);
    CHECK((ranges(plan, 0) == std::vector<int32_t>{0, 24, 27, 3, 24, 3}));  // merged across parts, never sorted
    const uint64_t last = 4;
    CHECK((ranges(plan, 0, &last) == std::vector<int32_t>{21, 3, 27, 3, 24, 3}));
    const char* names[] = {"sleeve"};
    CHECK(mmd_plan_mask(plan, names, 1, nullptr, 0) == 0);  // no vertex groups
    CHECK(mmd_plan_batches(plan, 1, 0, 1, nullptr, 0) == MMD_ERR_ARG);
    mmd_plan_destroy(plan);

    // A material that comes back, a gap, two that begin at one index and one before the last: all as given; an empty one is not.
    const mmd_face odd[] = {{0, 1, 0, 6, 1},  {0, 2, 6, 3, 1}, {0, 1, 9, 3, 1}, {0, 1, 15, 3, 1},
                            {0, 1, 15, 6, 1}, {0, 1, 3, 3, 1}, {0, 3, 24, 0, 1}};
    plan = mmd_plan_create(odd, 7, 1, 30, nullptr);
    CHECK((batches(plan, 0, 0, true) == Batches{{1, 0, 6}, {2, 6, 3}, {1, 9, 3}, {1, 15, 3}, {1, 15, 6}, {1, 3, 3}}));
    CHECK(mmd_plan_materials(plan, materials, 4) == 2);
    mmd_plan_destroy(plan);
    std::vector<mmd_face> many;
    for (int32_t i = 0; i < 20000; i++) many.push_back({0, 7, i * 6, 6, 1});
    plan = mmd_plan_create(many.data(), 20000, 1, 120000, nullptr);
    CHECK((batches(plan, 0, 0, true) == Batches{{7, 0, 120000}}));
    mmd_plan_destroy(plan);
    const mmd_face wrong[] = {{0, 0, -1, 3, 1}, {0, 0, 0, -3, 1}, {0, 0, INT32_MAX, 3, 1}};
    for (const mmd_face& f : wrong) CHECK(mmd_plan_create(&f, 1, 1, INT32_MAX, nullptr) == nullptr);

    const mmd_face outside{0, 1, 27, 6, 1};
    CHECK(mmd_plan_create(&outside, 1, 1, 30, nullptr) == nullptr && std::strstr(mmd_last_error(), "face 0") != nullptr);
    const mmd_face down[] = {{1, 1, 0, 3, 1}, {0, 1, 3, 3, 1}};
    CHECK(mmd_plan_create(down, 2, 2, 30, nullptr) == nullptr);
}

void test_sorted() {
    const int32_t materials[] = {20, 10, 20, 10, 30};
    int32_t order[5];
    mmd_plan* plan = mmd_plan_sorted(materials, 5, nullptr, order);
    CHECK(plan != nullptr && (std::vector<int32_t>(order, order + 5) == std::vector<int32_t>{0, 2, 1, 3, 4}));
    CHECK((batches(plan, 0, 0, true) == Batches{{20, 0, 6}, {10, 6, 6}, {30, 12, 3}}));
    CHECK((batches(plan, 0, 0, false) == Batches{{0, 0, 15}}));
    mmd_plan_destroy(plan);
    const int32_t same[] = {0, 0};
    plan = mmd_plan_sorted(same, 2, nullptr, order);
    CHECK(order[0] == 0 && order[1] == 1 && (batches(plan, 0, 0, true) == Batches{{0, 0, 6}}));
    mmd_plan_destroy(plan);
    CHECK(mmd_plan_sorted(nullptr, 2, nullptr, order) == nullptr && mmd_plan_sorted(same, -1, nullptr, order) == nullptr);
    plan = mmd_plan_sorted(nullptr, 0, nullptr, nullptr);
    CHECK(plan != nullptr && mmd_plan_parts(plan) == 1 && batches(plan, 0, 0, true).empty());
    mmd_plan_destroy(plan);
}

// Eight triangles of their own corners in two parts; "arm" holds triangles 1 and 2, "hand" 5 and 6.
struct Masked {
    std::vector<int32_t> indices;
    co_mask_plan* mask = nullptr;
    mmd_plan* plan = nullptr;

    Masked() {
        for (int32_t i = 0; i < 24; i++) indices.push_back(i);
        const int32_t keys[] = {0, 0, 0, 0, 1, 1, 1, 1};
        const char* names[] = {"arm", "hand"};
        const int32_t rows[] = {0, 6, 12};
        const int32_t vertices[] = {3, 4, 5, 6, 7, 8, 15, 16, 17, 18, 19, 20};
        mask = co_mask_plan_create(indices.data(), 24, 24, keys, 2, names, rows, vertices, nullptr);
        CHECK(mask != nullptr);
        const mmd_face faces[] = {{0, 5, 0, 12, 1}, {1, 6, 12, 12, 1}};
        plan = mmd_plan_create(faces, 2, 2, 24, mask);
        CHECK(plan != nullptr);
    }
    ~Masked() {
        mmd_plan_destroy(plan);
        co_mask_plan_destroy(mask);
    }
    Masked(const Masked&) = delete;
    Masked& operator=(const Masked&) = delete;

    // The original triangles the ranges of a view cover.
    [[nodiscard]] std::vector<int32_t> triangles(int32_t view, int32_t part) const {
        const int32_t* original = nullptr;
        co_mask_permutation(mask, &original);
        std::vector<int32_t> out;
        for (const auto& b : batches(plan, view, part, true)) {
            for (int32_t t = b[1] / 3; t < (b[1] + b[2]) / 3; t++) out.push_back(original[t]);
        }
        std::sort(out.begin(), out.end());
        return out;
    }
};

void test_masks() {
    const Masked m;
    const char* arm[] = {"arm", "no such group"};
    const char* both[] = {"hand", "arm"};
    const char* again[] = {"arm", "hand", "arm"};
    const int32_t without_arm = mmd_plan_mask(m.plan, arm, 2, nullptr, 0);
    CHECK(without_arm == 1 && mmd_plan_mask(m.plan, arm, 1, nullptr, 0) == 1);  // resolved once
    CHECK((m.triangles(without_arm, 0) == std::vector<int32_t>{0, 3}));
    CHECK((m.triangles(without_arm, 1) == std::vector<int32_t>{4, 5, 6, 7}));
    // A shadow leaves out what the figure does, and what is left keeps its material.
    for (const int32_t part : {0, 1}) {
        Batches lit = batches(m.plan, without_arm, part, true);
        for (const std::vector<int32_t>& b : lit) CHECK(b[0] == 5 + part);
        for (std::vector<int32_t>& b : lit) b[0] = 0;
        CHECK(lit == batches(m.plan, without_arm, part, false));
    }
    const int32_t bare = mmd_plan_mask(m.plan, both, 2, nullptr, 0);
    CHECK(bare == 2 && mmd_plan_mask(m.plan, again, 3, nullptr, 0) == 2);
    CHECK((m.triangles(bare, 0) == std::vector<int32_t>{0, 3}) && (m.triangles(bare, 1) == std::vector<int32_t>{4, 7}));
    const int32_t only_arm = mmd_plan_mask(m.plan, nullptr, 0, arm, 1);
    CHECK((m.triangles(only_arm, 0) == std::vector<int32_t>{1, 2}) && m.triangles(only_arm, 1).empty());
    CHECK((m.triangles(0, 0) == std::vector<int32_t>{0, 1, 2, 3}) && mmd_plan_mask(m.plan, nullptr, 0, nullptr, 0) == 0);
    int32_t left = 0;
    const std::vector<int32_t> r = ranges(m.plan, bare);
    for (size_t i = 1; i < r.size(); i += 2) left += r[i];
    CHECK(left == 12);  // four triangles
}

// The player and hair of a game as they ship: hundreds of faces a draw, and not an index or a material lost or out of its order.
void test_shipped() {
    for (const char* file : {"Mobs/SB_Player.sbe", "PlayerCustomize/SB_MHair1.sbe", "PlayerCustomize/SB_MHair2.sbe"}) {
        std::ifstream in(std::filesystem::path(CENDA_FIXTURES_ROOT) / "sbe" / file, std::ios::binary);
        const std::vector<char> raw((std::istreambuf_iterator<char>(in)), {});
        const std::vector<cenda::omformat::ZipEntry> entries = cenda::omformat::read_zip(std::as_bytes(std::span(raw)));
        const auto omo = std::find_if(entries.begin(), entries.end(), [](const auto& e) { return e.name == "model.omo"; });
        CHECK(omo != entries.end());
        if (omo == entries.end()) continue;
        mml_model* const model = mml_read(reinterpret_cast<const uint8_t*>(omo->data.data()), static_cast<int64_t>(omo->data.size()), 0);
        mml_mesh mesh{};
        CHECK(mml_mesh_get(model, &mesh) == 0);
        mmd_plan* const plan = mmd_plan_model(model);
        CHECK(plan != nullptr && mmd_plan_parts(plan) == mesh.part_count);
        size_t draws = 0;
        for (int32_t part = 0; plan != nullptr && part < mesh.part_count; part++) {
            for (const bool lit : {true, false}) {
                using Drawn = std::vector<std::pair<int32_t, int32_t>>;  // each index, and what it wears
                Drawn faces, drawn;
                for (int32_t f = 0; f < mesh.face_count; f++) {
                    const mml_face& face = mesh.faces[f];
                    if (face.part != part || (lit && face.lit == 0)) continue;
                    for (int32_t i = 0; i < face.count; i++) faces.emplace_back(face.first + i, lit ? face.material : 0);
                }
                std::vector<mmd_batch> b(static_cast<size_t>(mmd_plan_batches(plan, 0, part, lit ? 1 : 0, nullptr, 0)));
                mmd_plan_batches(plan, 0, part, lit ? 1 : 0, b.data(), static_cast<int32_t>(b.size()));
                for (const mmd_batch& one : b) {
                    for (int32_t i = 0; i < one.count; i++) drawn.emplace_back(one.first + i, one.material);
                }
                CHECK(drawn == faces);
                if (lit) draws += b.size();
            }
        }
        CHECK(draws > 0 && draws < static_cast<size_t>(mesh.face_count) / 100);
        CHECK(mmd_plan_materials(plan, nullptr, 0) == mesh.material_count);  // no picture was read for nothing
        mmd_plan_destroy(plan);
        mml_destroy(model);
    }
}

// ---- remaps ---------------------------------------------------------------------------------------

cr_rig* rig(const std::vector<std::pair<const char*, int32_t>>& joints, const std::vector<const char*>& ids) {
    std::vector<cr_joint_desc> desc(joints.size());
    std::vector<const char*> names;
    for (size_t i = 0; i < joints.size(); i++) {
        desc[i].parent = i == 0 ? -1 : 0;
        desc[i].kind = joints[i].second;
        for (float& s : desc[i].scale) s = 1;
        names.push_back(joints[i].first);
    }
    cr_rig* made = cr_rig_create(desc.data(), static_cast<int32_t>(desc.size()), ids.data(), names.data());
    CHECK(made != nullptr);
    return made;
}

void test_remap() {
    cr_rig* body = rig({{"Body", CR_JOINT_PART}, {"spine", CR_JOINT_BONE}, {"arm", CR_JOINT_BONE}, {"head", CR_JOINT_BONE}},
                       {"p0", "b-spine", "b-arm", "b-head"});
    // Another order, a renamed bone found by its id, one with another id found by its name, a mesh of its own.
    cr_rig* coat = rig({{"Coat", CR_JOINT_PART}, {"upper arm", CR_JOINT_BONE}, {"spine", CR_JOINT_BONE}},
                       {"c0", "b-arm", "b-other"});
    mmd_remap* remap = mmd_remap_create(coat, body);
    CHECK(remap != nullptr);
    int32_t from[3];
    CHECK(mmd_remap_joints(remap, from) == 3 && from[0] == 0 && from[1] == 2 && from[2] == 1);
    std::vector<float> pose(4 * 16);
    for (size_t i = 0; i < pose.size(); i++) pose[i] = static_cast<float>(i);
    std::vector<float> out(3 * 16);
    CHECK(mmd_remap_apply(remap, pose.data(), 4, out.data()) == MMD_OK);
    CHECK(out[0] == 0 && out[16] == 32 && out[31] == 47 && out[32] == 16);
    CHECK(mmd_remap_apply(remap, pose.data(), 2, out.data()) == MMD_ERR_ARG);  // a pose of something else
    CHECK(mmd_remap_apply(remap, pose.data(), 3, out.data()) == MMD_OK);       // the head is not read
    mmd_remap_destroy(remap);
    cr_rig* tail = rig({{"Tail", CR_JOINT_PART}, {"tail", CR_JOINT_BONE}}, {"t0", "b-tail"});
    CHECK(mmd_remap_create(tail, body) == nullptr && std::strstr(mmd_last_error(), "'tail'") != nullptr);
    for (cr_rig* r : {body, coat, tail}) cr_rig_destroy(r);
}

// ---- the fake GL ----------------------------------------------------------------------------------

using Enum = unsigned int;
constexpr Enum kTexBuffer = 0x8C2A, kTexture2D = 0x0DE1;

struct Call {
    int first, count, instances;
    unsigned program, picture;
    std::vector<float> joint_x;  // of joint 0 of each instance
    std::vector<float> glow;
    int rigid;
    float look_alpha;
    bool blend;
};

struct Fake {
    std::map<unsigned, std::vector<unsigned char>> buffers;
    std::map<Enum, unsigned> bound;
    std::map<unsigned, unsigned> texture_buffer;
    std::map<std::pair<unsigned, Enum>, unsigned> units;
    std::map<unsigned, unsigned> samplers;
    std::map<std::pair<unsigned, int>, int> ints;
    std::map<std::pair<unsigned, int>, std::vector<float>> floats;
    std::map<std::string, int> locations;
    std::map<Enum, bool> on;
    unsigned array = 0, active = 0, program = 0, next = 100;
    int depth_func = 0x0203, polygon_mode = 0x1B02;
    bool can_map = true;
    std::vector<Call> calls;
    int stores = 0;  // new stores for the pose stream
    int uniforms = 0;
    bool gpu_done = false;  // the GPU has caught up with every draw
    struct Read {
        unsigned buffer;
        std::ptrdiff_t from, to;
    };
    std::vector<Read> unread;  // what draws the GPU has not got to will read
} fake;

int location(const std::string& name) {
    return fake.locations.emplace(name, static_cast<int>(fake.locations.size()) + 1).first->second;
}
int value(const char* name) { return fake.ints[{fake.program, location(name)}]; }

void FAKE_GLAPI fk_gen(int n, unsigned* out) {
    for (int i = 0; i < n; i++) out[i] = fake.next++;
}
void FAKE_GLAPI fk_bind_buffer(Enum t, unsigned id) { fake.bound[t] = id; }
void FAKE_GLAPI fk_buffer_data(Enum t, std::ptrdiff_t size, const void* data, Enum) {
    std::vector<unsigned char>& b = fake.buffers[fake.bound[t]];
    b.assign(static_cast<size_t>(size), 0);
    if (data != nullptr) std::memcpy(b.data(), data, static_cast<size_t>(size));
    if (data == nullptr && size == 65536 * 16) fake.stores++;
}
void FAKE_GLAPI fk_buffer_sub_data(Enum t, std::ptrdiff_t at, std::ptrdiff_t size, const void* data) {
    std::vector<unsigned char>& b = fake.buffers[fake.bound[t]];
    CHECK(static_cast<size_t>(at + size) <= b.size());
    std::memcpy(b.data() + at, data, static_cast<size_t>(size));
}
void* FAKE_GLAPI fk_map(Enum t, std::ptrdiff_t at, std::ptrdiff_t size, unsigned) {
    // Mapped unsynchronized: nobody but the pass keeps it off what a draw has yet to read, a new store included.
    for (const Fake::Read& r : fake.unread) CHECK(r.buffer != fake.bound[t] || at >= r.to || at + size <= r.from);
    std::vector<unsigned char>& b = fake.buffers[fake.bound[t]];
    CHECK(static_cast<size_t>(at + size) <= b.size());
    return fake.can_map ? b.data() + at : nullptr;
}
unsigned char FAKE_GLAPI fk_unmap(Enum) { return 1; }
void* FAKE_GLAPI fk_fence(Enum, unsigned) { return &fake; }
Enum FAKE_GLAPI fk_wait(void* fence, unsigned, uint64_t) {
    CHECK(fence != nullptr);
    if (!fake.gpu_done) return 0x911B;  // TIMEOUT_EXPIRED
    fake.unread.clear();
    return 0x911A;  // ALREADY_SIGNALED
}
void FAKE_GLAPI fk_active(Enum unit) { fake.active = unit - 0x84C0; }
void FAKE_GLAPI fk_bind_texture(Enum t, unsigned id) { fake.units[{fake.active, t}] = id; }
void FAKE_GLAPI fk_bind_sampler(unsigned unit, unsigned id) { fake.samplers[unit] = id; }
void FAKE_GLAPI fk_tex_buffer(Enum, Enum, unsigned buffer) {
    fake.texture_buffer[fake.units[{fake.active, kTexBuffer}]] = buffer;
}
void FAKE_GLAPI fk_bind_array(unsigned id) { fake.array = id; }
void FAKE_GLAPI fk_use_program(unsigned id) { fake.program = id; }
void FAKE_GLAPI fk_uniform1i(int at, int v) {
    fake.ints[{fake.program, at}] = v;
    fake.uniforms++;
}
void FAKE_GLAPI fk_uniform1f(int at, float v) {
    fake.floats[{fake.program, at}] = {v};
    fake.uniforms++;
}
void FAKE_GLAPI fk_uniform4f(int at, float a, float b, float c, float d) {
    fake.floats[{fake.program, at}] = {a, b, c, d};
    fake.uniforms++;
}
void FAKE_GLAPI fk_enable(Enum what) { fake.on[what] = true; }
void FAKE_GLAPI fk_disable(Enum what) { fake.on[what] = false; }
unsigned char FAKE_GLAPI fk_is_enabled(Enum what) { return fake.on[what] ? 1 : 0; }
void FAKE_GLAPI fk_depth_func(Enum f) { fake.depth_func = static_cast<int>(f); }
void FAKE_GLAPI fk_polygon_mode(Enum, Enum m) { fake.polygon_mode = static_cast<int>(m); }

std::vector<float> stream(int texel) {
    const std::vector<unsigned char>& b = fake.buffers[fake.texture_buffer[fake.units[{31, kTexBuffer}]]];
    std::vector<float> v(4);
    CHECK(static_cast<size_t>(texel + 1) * 16 <= b.size());
    std::memcpy(v.data(), b.data() + static_cast<size_t>(texel) * 16, 16);
    return v;
}

void FAKE_GLAPI fk_draw_instanced(Enum, int count, Enum, const void* offset, int instances) {
    Call c{};
    c.first = static_cast<int>(reinterpret_cast<intptr_t>(offset) / 4);
    c.count = count;
    c.instances = instances;
    c.program = fake.program;
    c.picture = fake.units[{0, kTexture2D}];
    c.rigid = value("u_rigidJoint");
    const std::vector<float>& look = fake.floats[{fake.program, location("u_partLook")}];
    c.look_alpha = look.empty() ? -1 : look[0];
    c.blend = fake.on[0x0BE2];
    for (int i = 0; i < instances; i++) {
        c.joint_x.push_back(stream(value("u_jointBase") + i * value("u_jointStride") * 4 + 3)[0]);
        const int lights = value("u_instanceLights");
        c.glow.push_back(lights != 0 ? stream(lights - 1 + i)[1] : fake.floats[{fake.program, location("u_selfGlow")}].empty()
                                           ? -1
                                           : fake.floats[{fake.program, location("u_selfGlow")}][0]);
    }
    const std::ptrdiff_t from = std::ptrdiff_t{value("u_jointBase")} * 16;
    const std::ptrdiff_t texels = std::max(1, instances * value("u_jointStride") * 4);
    const int lit = value("u_instanceLights") != 0 ? instances : 0;
    fake.unread.push_back({fake.texture_buffer[fake.units[{31, kTexBuffer}]], from, from + (texels + lit) * 16});
    fake.calls.push_back(c);
}
void FAKE_GLAPI fk_draw(Enum mode, int count, Enum type, const void* offset) {
    fk_draw_instanced(mode, count, type, offset, 1);
}
void FAKE_GLAPI fk_get_integerv(Enum name, int* out) {
    *out = 0;
    if (name == 0x821B) *out = 4;
    if (name == 0x821C) *out = 1;
    if (name == 0x85B5) *out = static_cast<int>(fake.array);
    if (name == 0x84E0) *out = static_cast<int>(fake.active + 0x84C0);
    if (name == 0x8B8D) *out = static_cast<int>(fake.program);
    if (name == 0x0B74) *out = fake.depth_func;
    if (name == 0x0B40) *out = fake.polygon_mode;
    if (name == 0x8069) *out = static_cast<int>(fake.units[{fake.active, kTexture2D}]);
    if (name == 0x8C2C) *out = static_cast<int>(fake.units[{fake.active, kTexBuffer}]);
    if (name == 0x8919) *out = static_cast<int>(fake.samplers[fake.active]);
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
        {"glBufferSubData", proc(&fk_buffer_sub_data)},
        {"glMapBufferRange", proc(&fk_map)},
        {"glUnmapBuffer", proc(&fk_unmap)},
        {"glFenceSync", proc(&fk_fence)},
        {"glClientWaitSync", proc(&fk_wait)},
        {"glActiveTexture", proc(&fk_active)},
        {"glBindTexture", proc(&fk_bind_texture)},
        {"glBindSampler", proc(&fk_bind_sampler)},
        {"glTexBuffer", proc(&fk_tex_buffer)},
        {"glBindVertexArray", proc(&fk_bind_array)},
        {"glUseProgram", proc(&fk_use_program)},
        {"glUniform1i", proc(&fk_uniform1i)},
        {"glUniform1f", proc(&fk_uniform1f)},
        {"glUniform4f", proc(&fk_uniform4f)},
        {"glEnable", proc(&fk_enable)},
        {"glDisable", proc(&fk_disable)},
        {"glIsEnabled", proc(&fk_is_enabled)},
        {"glDepthFunc", proc(&fk_depth_func)},
        {"glPolygonMode", proc(&fk_polygon_mode)},
        {"glDrawElements", proc(&fk_draw)},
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

// ---- draws ----------------------------------------------------------------------------------------

std::vector<float> poses(int32_t instances, int32_t joints) {
    std::vector<float> out(static_cast<size_t>(instances * joints) * 16);
    for (int32_t i = 0; i < instances; i++) out[static_cast<size_t>(i * joints) * 16 + 12] = static_cast<float>(i + 1);
    return out;
}

void host_state() {
    fake.on = {{0x0B71, false}, {0x0B44, true}, {0x0BE2, false}};
    fake.depth_func = 0x0207;
    fake.array = 8;
    fake.program = 9;
    fake.active = 4;
    fake.units[{0, kTexture2D}] = 55;
    fake.samplers[0] = 66;
}
void check_host_state() {
    CHECK(!fake.on[0x0B71] && fake.on[0x0B44] && !fake.on[0x0BE2] && fake.depth_func == 0x0207);
    CHECK(fake.array == 8 && fake.program == 9 && fake.active == 4);
    CHECK((fake.units[{0, kTexture2D}] == 55) && fake.samplers[0] == 66 && fake.bound[kTexBuffer] == 0);
    CHECK(fake.polygon_mode == 0x1B02);
}

void test_draws() {
    const mmd_pass_desc desc{"v", "f", "v", "f"};
    mmd_pass* pass = mmd_pass_create(&desc);
    CHECK(pass != nullptr && mmd_pass_program(pass) != 0);
    const Masked m;
    mmd_mesh* mesh = mmd_mesh_create(0);
    const std::vector<float> positions(24 * 3);
    CHECK(mmd_mesh_positions(mesh, positions.data(), 0, 24, 24) == MMD_OK);
    CHECK(mmd_mesh_positions(mesh, positions.data(), 0, 4, 20) == MMD_ERR_ARG);  // another size, not all of it
    CHECK(mmd_mesh_positions(mesh, positions.data(), 22, 4, 24) == MMD_ERR_ARG);
    CHECK(mmd_mesh_indices(mesh, m.indices.data(), 24) == MMD_OK);
    mmd_mesh_info info;
    CHECK(mmd_mesh_info_of(mesh, &info) == MMD_OK && info.vertices == 24 && info.indices == 24 && info.has == 0);
    CHECK(info.bytes == 24 * 12 + 24 * 4 && info.uploaded_bytes == info.bytes);

    mmd_view view{};
    mmd_material materials[2] = {};
    materials[0] = {5, 70, {1, 1, 1, 1}, 0, 0, {}};
    materials[1] = {6, 0, {1, 0, 0, 1}, 0, 0, {}};
    std::vector<float> pose = poses(1, 2);
    mmd_draw d{};
    d.mesh = mesh;
    d.plan = m.plan;
    d.instances = 1;
    d.joints = pose.data();
    d.joint_count = 2;
    d.materials = materials;
    d.material_count = 2;

    // Without a skin each part follows a joint of its own.
    host_state();
    CHECK(mmd_draw_lit(pass, &view, &d) == 2);
    check_host_state();
    CHECK(fake.calls.size() == 2 && fake.calls[0].rigid == 1 && fake.calls[1].rigid == 2);
    CHECK(fake.calls[0].picture == 70 && fake.calls[0].count == 12 && fake.calls[1].first == 12);
    CHECK(fake.calls[0].look_alpha == 1 && fake.calls[0].glow[0] == 0 && !fake.calls[0].blend);
    d.joint_count = 1;
    CHECK(mmd_draw_lit(pass, &view, &d) == MMD_ERR_ARG);
    d.joint_count = 2;

    // A sprite transition's time, and none for the draws after it.
    const auto transition = [&] { return fake.floats[{mmd_pass_program(pass), fake.locations["u_transition"]}].at(0); };
    CHECK(transition() == -1);
    d.flags = MMD_TRANSITION;
    d.transition = 0.25F;
    CHECK(mmd_draw_lit(pass, &view, &d) == 2 && transition() == 0.25F);
    d.transition = 7;
    CHECK(mmd_draw_lit(pass, &view, &d) == 2 && transition() == 1);
    d.flags = 0;
    CHECK(mmd_draw_lit(pass, &view, &d) == 2 && transition() == -1);
    fake.calls.clear();

    // What did not change is not sent again.
    fake.uniforms = 0;
    CHECK(mmd_draw_lit(pass, &view, &d) == 2);
    CHECK(fake.uniforms <= 8);

    // Skinned; a hidden part, a hidden group, looks, no material for the rest.
    const std::vector<uint32_t> skin(24 * 2, 1);
    const uint16_t influence[2] = {0, 65535};
    CHECK(mmd_mesh_skin(mesh, skin.data(), 24, influence, 1) == MMD_OK);
    const uint64_t second = 2;
    const char* hand[] = {"hand"};
    const float looks[8] = {1, 0, 0, 0, 0.25F, 0, 0, 0};
    d.parts = &second;
    d.part_words = 1;
    d.mask = mmd_plan_mask(m.plan, hand, 1, nullptr, 0);
    d.looks = looks;
    d.flags = MMD_TRANSLUCENT;
    const float light[2] = {0.5F, 0.75F};
    d.light = light;
    fake.calls.clear();
    host_state();
    const int32_t drawn = mmd_draw_lit(pass, &view, &d);
    check_host_state();
    CHECK(drawn == static_cast<int32_t>(fake.calls.size()) && drawn >= 1);
    int covered = 0;
    for (const Call& c : fake.calls) {
        covered += c.count;
        CHECK(c.rigid == 0 && c.blend && c.look_alpha == 0.25F && c.glow[0] == 0.75F && c.first >= 12);
    }
    CHECK(covered == 6);
    d.material_count = 1;
    CHECK(mmd_draw_lit(pass, &view, &d) == 0);
    const float red[4] = {1, 0, 0, 1};
    CHECK(mmd_draw_flat(pass, &view, &d, red, 0) == drawn);  // looks at no material
    host_state();
    CHECK(mmd_draw_flat(pass, &view, &d, red, 1) == drawn);
    check_host_state();

    // Many: one call a range, their light beside their poses, in as many pieces as a buffer texture takes.
    for (const bool mapped : {true, false}) {
        fake.can_map = mapped;
        constexpr int32_t kMany = 10000;
        pose = poses(kMany, 2);
        std::vector<float> lights;
        for (int32_t i = 0; i < kMany; i++) {
            lights.push_back(1);
            lights.push_back(static_cast<float>(i));
        }
        mmd_draw many{};
        many.mesh = mesh;
        many.plan = m.plan;
        many.instances = kMany;
        many.joints = pose.data();
        many.joint_count = 2;
        many.materials = materials;
        many.material_count = 2;
        many.light = lights.data();
        fake.calls.clear();
        CHECK(mmd_draw_lit(pass, &view, &many) == 4);
        CHECK(fake.calls.size() == 4 && fake.calls[0].instances == 65536 / 9);
        std::vector<float> seen;
        for (size_t c = 0; c < fake.calls.size(); c += 2) {
            const Call& call = fake.calls[c];
            for (size_t i = 0; i < call.joint_x.size(); i++) {
                CHECK(call.joint_x[i] == call.glow[i] + 1);
                seen.push_back(call.glow[i]);
            }
        }
        CHECK(seen.size() == size_t{kMany} && std::is_sorted(seen.begin(), seen.end()) && seen.back() == kMany - 1);
    }
    // The GPU was behind all along, so every full page got another beside it; once it caught up they are used again.
    CHECK(fake.stores >= 4);
    const int stores = fake.stores;
    fake.can_map = true;
    fake.gpu_done = true;
    pose = poses(1, 2);
    mmd_draw one{};
    one.mesh = mesh;
    one.plan = m.plan;
    one.instances = 1;
    one.joints = pose.data();
    one.joint_count = 2;
    one.materials = materials;
    one.material_count = 2;
    for (int i = 0; i < 20000; i++) CHECK(mmd_draw_lit(pass, &view, &one) == 2);
    CHECK(fake.stores == stores);
    d.instances = 0;
    CHECK(mmd_draw_lit(pass, &view, &d) == MMD_ERR_ARG);
    mmd_mesh_destroy(mesh);
    mmd_pass_destroy(pass);
}

// The shape keys' weights are all that a frame sends, one number a key, each in its range.
void test_weights() {
    const char* names[] = {"slide", "tilt"};
    const float params[] = {0, 0, 1, 0.25F, -1, 1}, deltas[] = {1, 0, 0, 0, 0, 0.25F};
    const int32_t offsets[] = {0, 1, 2}, vertices[] = {0, 1};
    cr_morphs* const keys = cr_morphs_create(3, 2, names, params, offsets, vertices, deltas, nullptr);
    mmd_mesh* const mesh = mmd_mesh_create(0);
    const float xyz[9] = {};
    CHECK(mmd_mesh_positions(mesh, xyz, 0, 3, 3) == MMD_OK && mmd_mesh_weights_of(mesh, nullptr, 0, nullptr, 0) == 0);
    CHECK(mmd_mesh_morphs(mesh, keys) == MMD_OK);
    mmd_mesh_info info;
    CHECK(mmd_mesh_info_of(mesh, &info) == MMD_OK && info.has == MMD_MESH_MORPHS);
    const int64_t before = info.uploaded_bytes;
    const float weights[] = {3, -0.5F};
    CHECK(mmd_mesh_weights(mesh, weights, 2) == MMD_OK && mmd_mesh_info_of(mesh, &info) == MMD_OK);
    CHECK(info.uploaded_bytes - before == 8);
    const float sent[] = {1, -0.5F};
    CHECK(std::any_of(fake.buffers.begin(), fake.buffers.end(),
                      [&](const auto& b) { return b.second.size() == 8 && std::memcmp(b.second.data(), sent, 8) == 0; }));
    float w[2] = {9, 9};
    CHECK(mmd_mesh_weights_of(mesh, weights, 2, w, 2) == 2 && w[0] == 1 && w[1] == -0.5F);
    CHECK(mmd_mesh_weights_of(mesh, nullptr, 0, w, 2) == 2 && w[0] == 0 && w[1] == 0.25F);  // their defaults
    CHECK(mmd_mesh_weights_of(mesh, weights, 1, w, 2) == 2 && w[0] == 1 && w[1] == 0);      // one that is missing is 0
    mmd_mesh_destroy(mesh);
    cr_morphs_destroy(keys);
}

// A loaded model goes up whole, and its plan is the one its faces make.
void test_loaded_model() {
    co_doc* const doc = co_doc_create();
    const float xyz[] = {0, 0, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0}, uv[] = {0, 0, 1, 0, 1, 1, 0, 1};
    const int32_t indices[] = {0, 1, 2, 0, 2, 3}, faces[] = {0, 1};
    co_doc_mesh_set_array(doc, CO_MESH_VERTICES, xyz, 12);
    co_doc_mesh_set_array(doc, CO_MESH_TEX_COORDS, uv, 8);
    co_doc_mesh_set_array(doc, CO_MESH_INDICES, indices, 6);
    co_doc_mesh_set_array(doc, CO_MESH_TRIANGLE_FACE_IDS, faces, 2);
    const co_face_mapping mapping{1, 4, 0, 0, 1, 1, 0, 0};
    const co_material red{"red", nullptr, nullptr, 4, 0, -1, 1, {1, 0, 0, 1}};
    co_doc_face_mappings_set(doc, &mapping, 1);
    co_doc_materials_set(doc, &red, 1);
    const uint32_t smooth = 1;
    co_doc_shading_set_smooth(doc, &smooth, 1);
    mml_model* const model = mml_load(doc, 0);
    co_doc_destroy(doc);
    CHECK(model != nullptr);
    mml_mesh m{};
    mml_mesh_get(model, &m);

    mmd_mesh* const mesh = mmd_mesh_create(0);
    CHECK(mmd_mesh_model(mesh, model) == MMD_OK && mmd_mesh_model(mesh, nullptr) == MMD_ERR_ARG);
    mmd_mesh_info info;
    CHECK(mmd_mesh_info_of(mesh, &info) == MMD_OK && info.vertices == 4 && info.indices == 6);
    CHECK(info.has == ((m.normals != nullptr ? MMD_MESH_NORMALS : 0) | MMD_MESH_SKIN));
    const auto sent = [](const void* data, size_t size) {
        return std::any_of(fake.buffers.begin(), fake.buffers.end(), [&](const auto& b) {
            return b.second.size() == size && std::memcmp(b.second.data(), data, size) == 0;
        });
    };
    CHECK(sent(xyz, sizeof xyz) && sent(uv, sizeof uv) && sent(indices, sizeof indices));
    CHECK(m.normals != nullptr && sent(m.normals, 16) && sent(m.skin_ranges, 32) && sent(m.influences, 16));
    mmd_mesh_destroy(mesh);

    mmd_plan* const plan = mmd_plan_model(model);
    CHECK(plan != nullptr && mmd_plan_parts(plan) == 1);
    CHECK(batches(plan, 0, 0, true) == Batches({{4, 3, 3}}) && batches(plan, 0, 0, false) == Batches({{0, 0, 6}}));
    CHECK(mmd_plan_model(nullptr) == nullptr);
    mmd_plan_destroy(plan);
    mml_destroy(model);
}

}  // namespace

int main() {
    CHECK(mmd_abi_version() == MMD_ABI_VERSION);
    test_plan();
    test_sorted();
    test_masks();
    test_shipped();
    test_remap();
    mmd_mesh* early = mmd_mesh_create(0);
    CHECK(mmd_mesh_indices(early, nullptr, 0) == MMD_ERR_GL);
    mmd_mesh_destroy(early);
    CHECK(cx_gl_load(&fake_proc) == 0);
    mgs_guard(1);
    test_draws();
    test_weights();
    test_loaded_model();
    const std::string left = mgs_report();
    if (!left.empty()) std::fprintf(stderr, "left changed: %s\n", left.c_str());
    CHECK(left.empty() && mgs_checked() > 0);
    if (failures == 0) std::puts("model_draw_test: ok");
    return failures == 0 ? 0 : 1;
}
