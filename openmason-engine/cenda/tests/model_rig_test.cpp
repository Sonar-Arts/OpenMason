// model_rig ctest: bones, sockets, weights, shape keys and vertex groups of a model that is edited (mason/model_rig.h). The first cases are those of
// the Java stores this replaced (BoneStoreTest, AttachmentStoreTest, SkinMirrorMapTest, SkinStoreReconcileTest, VertexDataAuthoringTest,
// RigEditHistoryTest); that the same edits give the same files is shown by editor_meshes.

#include "mason/model_rig.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace {

int failures = 0;
std::string current;

#define CHECK(cond)                                                                                                          \
    do {                                                                                                                     \
        if (!(cond)) {                                                                                                       \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s [%s]\n", __FILE__, __LINE__, #cond, current.c_str());              \
            ++failures;                                                                                                      \
        }                                                                                                                    \
    } while (0)

struct Destroy {
    void operator()(med_model* m) const { med_destroy(m); }
    void operator()(med_snapshot* s) const { med_snapshot_destroy(s); }
    void operator()(co_doc* d) const { co_doc_destroy(d); }
    void operator()(cr_morphs* m) const { cr_morphs_destroy(m); }
    void operator()(co_mask_plan* p) const { co_mask_plan_destroy(p); }
    void operator()(co_mesh* m) const { co_mesh_destroy(m); }
};
template <typename T>
using Own = std::unique_ptr<T, Destroy>;
using Model = Own<med_model>;
using Vec = std::array<float, 3>;

bool near(float a, float b, float by = 1e-5f) { return std::fabs(a - b) <= by * std::max(1.0f, std::fabs(b)); }
bool near(const Vec& a, const Vec& b, float by = 1e-5f) { return near(a[0], b[0], by) && near(a[1], b[1], by) && near(a[2], b[2], by); }

co_bone bone(const char* id, const char* parent, Vec origin, Vec pos, Vec rot, Vec end) {
    co_bone b{id, id, parent, {}, {}, {}, {}};
    std::ranges::copy(origin, b.origin);
    std::ranges::copy(pos, b.pos);
    std::ranges::copy(rot, b.rot);
    std::ranges::copy(end, b.endpoint);
    return b;
}
co_bone plain(const char* id, const char* parent = nullptr, Vec pos = {0, 0, 0}) { return bone(id, parent, {0, 0, 0}, pos, {0, 0, 0}, {0, 1, 0}); }

int32_t put(med_model* m, const co_bone& b) {
    med_change c{};
    return med_bone_put(m, &b, &c);
}

int32_t place_of(const med_model* m, std::string_view id) {
    for (int32_t i = 0; i < med_bone_count(m); ++i) {
        co_bone b{};
        if (med_bone_at(m, i, &b) == MED_OK && id == b.id) return i;
    }
    return -1;
}

Vec point_of(med_model* m, const char* id, bool tail) {
    float f[16] = {};
    CHECK(med_bone_frame(m, place_of(m, id), tail ? 1 : 0, f) == MED_OK);
    return {f[12], f[13], f[14]};
}

// A part of a strip of n quads along +x: 2 (n + 1) vertices.
struct Strip {
    std::vector<float> xyz, uv;
    std::vector<int32_t> indices, faces;
    Strip(int n, float y) {
        for (int i = 0; i <= n; ++i) xyz.insert(xyz.end(), {static_cast<float>(i), y, 0, static_cast<float>(i), y + 1, 0});
        for (int i = 0; i < n; ++i) {
            const int b = i * 2;
            indices.insert(indices.end(), {b, b + 2, b + 1, b + 1, b + 2, b + 3});
            faces.insert(faces.end(), {i, i});
        }
        uv.resize(xyz.size() / 3 * 2);
    }
    med_geometry geometry() const {
        const auto n = [](const auto& v, size_t by) { return static_cast<int32_t>(v.size() / by); };
        return {xyz.data(), uv.data(), indices.data(), faces.data(), n(xyz, 3), n(indices, 1), n(faces, 1), n(faces, 2)};
    }
};

int32_t add(med_model* m, const char* id, const med_geometry& g, Vec at = {0, 0, 0}, const char* parent = nullptr) {
    med_part p{};
    p.id = p.name = id;
    p.parent = parent;
    p.visible = 1;
    std::ranges::copy(at, p.position);
    std::ranges::fill(p.scale, 1.0f);
    med_change c{};
    return med_part_add(m, &p, &g, &c);
}
int32_t add_shape(med_model* m, const char* id, int32_t shape, Vec size = {1, 1, 1}, Vec at = {0, 0, 0}) {
    med_geometry g{};
    CHECK(med_shape(shape, size.data(), &g) == MED_OK);
    return add(m, id, g, at);
}

struct Two {
    Model m{med_create(0)};
    Strip strip_a{2, 0}, strip_b{1, 5};
    int32_t a = add(m.get(), "a", strip_a.geometry()), b = add(m.get(), "b", strip_b.geometry());
};

// ---- What the rows are, by way of a document

Own<co_doc> saved(med_model* m) {
    Own<co_doc> d(co_doc_create());
    CHECK(med_rig_save(m, d.get()) == MED_OK);
    return d;
}

std::map<int32_t, float> members(med_model* m, const std::string& group, const std::string& part) {
    const auto d = saved(m);
    int32_t groups = 0, parts = 0, rows = 0;
    co_doc_vertex_group_counts(d.get(), &groups, &parts, &rows);
    const auto n = [](int32_t v) { return static_cast<size_t>(v); };
    std::vector<const char*> names(n(groups)), ids(n(parts));
    std::vector<int32_t> group_parts(n(groups) + 1), part_rows(n(parts) + 1), vertices(n(rows));
    std::vector<float> weights(n(rows));
    co_doc_vertex_groups_get(d.get(), names.data(), group_parts.data(), ids.data(), part_rows.data(), vertices.data(), weights.data());
    std::map<int32_t, float> out;
    for (size_t g = 0; g < names.size(); ++g) {
        for (auto p = n(group_parts[g]); names[g] == group && p < n(group_parts[g + 1]); ++p) {
            for (auto r = n(part_rows[p]); ids[p] == part && r < n(part_rows[p + 1]); ++r) out[vertices[r]] = weights[r];
        }
    }
    return out;
}

std::map<int32_t, Vec> moves(med_model* m, const std::string& key, const std::string& part) {
    const auto d = saved(m);
    int32_t keys = 0, parts = 0, rows = 0;
    co_doc_morph_counts(d.get(), &keys, &parts, &rows);
    const auto n = [](int32_t v) { return static_cast<size_t>(v); };
    std::vector<const char*> names(n(keys)), ids(n(parts));
    std::vector<int32_t> key_parts(n(keys) + 1), part_rows(n(parts) + 1), vertices(n(rows));
    std::vector<float> xyz(n(rows) * 3);
    co_doc_morphs_get(d.get(), names.data(), nullptr, key_parts.data(), ids.data(), nullptr, part_rows.data(), vertices.data(), xyz.data(), nullptr);
    std::map<int32_t, Vec> out;
    for (size_t k = 0; k < names.size(); ++k) {
        for (auto p = n(key_parts[k]); names[k] == key && p < n(key_parts[k + 1]); ++p) {
            for (auto r = n(part_rows[p]); ids[p] == part && r < n(part_rows[p + 1]); ++r) out[vertices[r]] = {xyz[r * 3], xyz[r * 3 + 1], xyz[r * 3 + 2]};
        }
    }
    return out;
}

std::string key_name(const med_model* m, int32_t place) {
    med_key k{};
    return med_key_at(m, place, &k) == MED_OK ? k.name : "";
}
std::string group_name(const med_model* m, int32_t place) {
    med_group g{};
    return med_group_at(m, place, &g) == MED_OK ? g.name : "";
}
std::map<std::string, float> weights_at(const med_model* m, int32_t part, int32_t vertex) {
    const char* joints[16];
    float w[16];
    std::map<std::string, float> out;
    const int32_t n = med_weights_at(m, part, vertex, joints, w, 16);
    for (int32_t i = 0; i < n; ++i) out[joints[i]] = w[i];
    return out;
}
std::vector<int32_t> results(med_model* m) {
    const int32_t* p = nullptr;
    const int64_t n = med_results(m, &p);
    return {p, p + n};
}
std::string why() { return med_last_error(); }

// ---- Bones ---------------------------------------------------------------------------------------------------------------------

void chains() {
    current = "chains";
    const Model m(med_create(0));
    // Children before parents, on purpose. 90 degree turns, so that one can say where everything is.
    put(m.get(), bone("tip", "mid", {0, 0, 0}, {0, 0, 0}, {0, 0, 0}, {0, 0, 3}));
    put(m.get(), bone("root", nullptr, {1, 2, 3}, {1, 0, 0}, {0, 0, 90}, {0, 2, 0}));
    put(m.get(), bone("mid", "root", {0, 1, 0}, {0, 0, 1}, {0, 90, 0}, {1, 0, 0}));
    CHECK(near(point_of(m.get(), "root", false), {2, 2, 3}));
    CHECK(near(point_of(m.get(), "root", true), {0, 2, 3}));   // its y points to -x
    CHECK(near(point_of(m.get(), "mid", false), {-1, 2, 4}));  // from the tail
    CHECK(near(point_of(m.get(), "mid", true), {-1, 2, 3}));   // x turned to -z
    CHECK(near(point_of(m.get(), "tip", false), {-1, 2, 3}));
    CHECK(near(point_of(m.get(), "tip", true), {-1, 5, 3}));   // z turned to x, then to y
    float f[16];
    CHECK(med_bone_frame(m.get(), 7, 0, f) == MED_ERR_RANGE && !why().empty());
}

void circles_are_cut() {
    current = "circles";
    const Model m(med_create(0));
    put(m.get(), plain("x", "y", {1, 0, 0}));
    put(m.get(), plain("y", "x", {0, 1, 0}));
    put(m.get(), plain("self", "self", {0, 0, 2}));
    point_of(m.get(), "x", false);
    point_of(m.get(), "y", true);
    CHECK(near(point_of(m.get(), "self", false), {0, 0, 2}));
    // One through a part.
    const int32_t part = add_shape(m.get(), "part", MED_CUBE);
    put(m.get(), plain("hand", "part"));
    med_change c{};
    CHECK(med_part_attach(m.get(), part, "hand", &c) == MED_OK);
    const Vec at = point_of(m.get(), "hand", true);
    CHECK(std::isfinite(at[0]) && std::isfinite(at[1]));
}

void bone_list() {
    current = "bone list";
    const Model m(med_create(0));
    for (const co_bone& b : {plain("p"), plain("c", "p"), plain("d")}) put(m.get(), b);
    CHECK(put(m.get(), plain("p", nullptr, {4, 0, 0})) == 0 && med_bone_count(m.get()) == 3);  // keeps its place
    CHECK(near(point_of(m.get(), "c", false)[0], 4));
    med_change c{};
    CHECK(med_bone_attach(m.get(), 0, "c", &c) == MED_NONE);  // hangs from it itself
    CHECK(med_bone_attach(m.get(), 0, "p", &c) == MED_NONE);
    CHECK(med_bone_attach(m.get(), 2, "c", &c) == MED_OK && (c.flags & MED_BONES));
    CHECK(med_bone_attach(m.get(), 2, "c", &c) == MED_NONE && c.flags == 0);
    CHECK(med_bone_remove(m.get(), 0, &c) == MED_OK);
    co_bone left{};
    CHECK(med_bone_at(m.get(), 0, &left) == MED_OK && left.id == std::string("c") && left.parent_bone_id == nullptr);
    CHECK(near(point_of(m.get(), "c", false)[0], 0));
}

Vec first_vertex(med_model* m) {
    const void* p = nullptr;
    if (med_array(m, MED_POSITIONS, &p) < 3) return {};
    const auto* xyz = static_cast<const float*>(p);
    return {xyz[0], xyz[1], xyz[2]};
}

void parts_and_bones() {
    current = "parts and bones";
    const Model m(med_create(0));
    const int32_t body = add_shape(m.get(), "body", MED_CUBE, {1, 1, 1}, {0, 2, 0});
    const int32_t hand = add_shape(m.get(), "hand", MED_CUBE, {1, 1, 1}, {3, 5, 0});
    put(m.get(), bone("arm", "body", {0, 0, 0}, {1, 0, 0}, {0, 0, 90}, {0, 1, 0}));
    CHECK(near(point_of(m.get(), "arm", false), {1, 2, 0}));  // where the part puts it
    // The bone reaches for the part, which stays where it is.
    med_change c{};
    CHECK(med_bone_bind(m.get(), 0, hand, &c) == MED_OK && (c.flags & MED_BONES));
    CHECK(near(point_of(m.get(), "arm", true), {3, 5, 0}));
    float world[16];
    med_part_world(m.get(), hand, world);
    CHECK(near(Vec{world[12], world[13], world[14]}, {3, 5, 0}));
    // The body moves both.
    const float to[12] = {0, 0, 0, 0, 3, 0, 0, 0, 0, 1, 1, 1};
    CHECK(med_parts_transform(m.get(), &body, to, 1, &c) == 1);
    med_part_world(m.get(), hand, world);
    CHECK(near(Vec{world[12], world[13], world[14]}, {3, 6, 0}));
    // A turn of the bone bakes the mesh anew, and one of a bone without parts does not.
    const Vec before = first_vertex(m.get());
    co_bone arm{};
    med_bone_at(m.get(), 0, &arm);
    arm.rot[2] = 0;
    CHECK(med_bone_put(m.get(), &arm, &c) == 0 && (c.flags & MED_BAKED));
    med_part_world(m.get(), hand, world);
    CHECK(!near(Vec{world[12], world[13], world[14]}, {3, 6, 0}));
    CHECK(near(first_vertex(m.get()), before));  // the body's
    co_bone loose = plain("loose");
    CHECK(med_bone_put(m.get(), &loose, &c) == 1 && !(c.flags & MED_BAKED) && (c.flags & MED_BONES));
    // While held it is only noted.
    med_parts_hold(m.get());
    med_bone_at(m.get(), 0, &arm);
    arm.rot[2] = 45;
    CHECK(med_bone_put(m.get(), &arm, &c) == 0 && !(c.flags & MED_BAKED));
    CHECK(med_parts_release(m.get(), &c) == 1 && (c.flags & MED_BAKED));
    // Without its parent a bone is a root, without its bone a part.
    CHECK(med_part_remove(m.get(), body, &c) == MED_OK);
    CHECK(near(point_of(m.get(), "arm", false), {1, 0, 0}));
}

// ---- Sockets --------------------------------------------------------------------------------------------------------------------

co_attachment socket(const char* id, const char* name, Vec at) {
    co_attachment s{id, name, nullptr, nullptr, {}, {}, {1, 1, 1}, 0};
    std::ranges::copy(at, s.pos);
    return s;
}

void sockets() {
    current = "sockets";
    const Model m(med_create(0));
    med_change c{};
    for (const co_attachment& s : {socket("a1", "face", {0, 1.5f, 0.25f}), socket("a2", "hat", {0, 2, 0})}) med_socket_put(m.get(), &s, &c);
    CHECK(c.flags & MED_BONES);
    const co_attachment moved = socket("a1", "moved", {1, 1, 1});
    CHECK(med_socket_put(m.get(), &moved, &c) == 1 && med_socket_count(m.get()) == 2);  // an edited one is the last
    co_attachment got{};
    CHECK(med_socket_at(m.get(), 1, &got) == MED_OK && got.name == std::string("moved") && got.pos[0] == 1);
    CHECK(med_socket_remove(m.get(), 0, &c) == MED_OK && med_socket_count(m.get()) == 1);
    CHECK(med_socket_remove(m.get(), 1, &c) == MED_ERR_RANGE);

    // On faces: in the middle, with +Z out of them.
    const int32_t cube = add_shape(m.get(), "cube", MED_CUBE, {2, 2, 2}, {0, 1, 0});
    med_part p{};
    med_part_at(m.get(), cube, &p);
    for (int32_t f = p.face_start; f < p.face_start + p.face_count; ++f) {
        const std::string id = "on" + std::to_string(f);
        const int32_t made = med_socket_on_face(m.get(), f, id.c_str(), &c);
        CHECK(made >= 0 && med_socket_at(m.get(), made, &got) == MED_OK);
        CHECK(got.parent_part_id == std::string("cube") && got.name == "socket_face_" + std::to_string(f));
        constexpr double turn = 3.14159265358979 / 180;
        const double x = got.rot[0] * turn, y = got.rot[1] * turn;
        const Vec out{static_cast<float>(std::sin(y)), static_cast<float>(-std::sin(x) * std::cos(y)), static_cast<float>(std::cos(x) * std::cos(y))};
        CHECK(near({got.pos[0], got.pos[1] - 1, got.pos[2]}, out));  // a unit from the middle of the cube
    }
    const int32_t again = med_socket_on_face(m.get(), p.face_start, "again", &c);
    CHECK(med_socket_at(m.get(), again, &got) == MED_OK && got.name == "socket_face_" + std::to_string(p.face_start) + "_2");
    CHECK(med_socket_on_face(m.get(), 999, "none", &c) == MED_ERR_RANGE);
}

// ---- Weights --------------------------------------------------------------------------------------------------------------------

void mirrored_names() {
    current = "mirrored names";
    const std::pair<const char*, const char*> pairs[] = {
        {"arm_l", "arm_r"}, {"arm_r", "arm_l"}, {"Arm.L", "Arm.R"}, {"l_hand", "r_hand"}, {"hand_L_01", "hand_R_01"}, {"leg-r", "leg-l"},
        {"LeftLeg", "RightLeg"}, {"leg_left", "leg_right"}, {"armRight", "armLeft"}, {"LEFT_EYE", "RIGHT_EYE"}, {"right", "left"}, {"ArmL", "ArmR"},
        {"LArm", "RArm"}, {"upright", nullptr}, {"leftover", nullptr}, {"body", nullptr}, {"Leg", nullptr}, {"tail", nullptr}, {"", nullptr}};
    for (const auto& [name, other] : pairs) {
        const char* const got = med_mirrored_name(name);
        CHECK((got == nullptr) == (other == nullptr) && (got == nullptr || std::strcmp(got, other) == 0));
    }
    CHECK(med_mirrored_name(nullptr) == nullptr);
}

void weights_follow() {
    current = "weights follow";
    Two t;
    med_model* const m = t.m.get();
    put(m, plain("bone"));
    const char* id = "bone";
    const float one = 1;
    med_change c{};
    CHECK(med_weights_set(m, t.a, 5, &id, &one, 1, &c) == MED_OK && (c.flags & MED_WEIGHTS));
    CHECK(med_weighted_vertices(m, t.a) == 1 && weights_at(m, t.a, 5)["bone"] == 1);
    // A new vertex beside it takes its weights, the others keep theirs.
    Strip grown = t.strip_a;
    grown.xyz.insert(grown.xyz.end(), {1.9f, 1.05f, 0});
    grown.uv.insert(grown.uv.end(), 2, 0.0f);
    CHECK(med_part_set_geometry(m, t.a, std::array{grown.geometry()}.data(), &c) == MED_OK && (c.flags & MED_WEIGHTS));
    CHECK(med_weighted_vertices(m, t.a) == 2 && weights_at(m, t.a, 6)["bone"] == 1 && weights_at(m, t.a, 5)["bone"] == 1 && weights_at(m, t.a, 4).empty());
    // One that counts for nothing changes nothing, and a part that goes takes its own along.
    CHECK(med_weights_set(m, t.a, 99, &id, &one, 1, &c) == MED_ERR_RANGE);
    const Own<med_snapshot> before(med_capture(m));
    CHECK(med_part_remove(m, t.a, &c) == MED_OK && (c.flags & MED_WEIGHTS));
    CHECK(med_restore(m, before.get(), nullptr, &c) == MED_OK && (c.flags & MED_WEIGHTS));
    CHECK(med_weighted_vertices(m, t.a) == 2);
}

void weights_of_a_bone_that_goes() {
    current = "a bone goes";
    Two t;
    med_model* const m = t.m.get();
    put(m, plain("one"));
    put(m, plain("two"));
    const char* ids[] = {"one", "two"};
    const float w[] = {0.75f, 0.25f};
    med_change c{};
    med_weights_set(m, t.a, 0, ids, w, 2, &c);
    med_weights_set(m, t.a, 1, ids, w, 1, &c);
    const Own<med_snapshot> with(med_capture(m));
    CHECK(med_bone_remove(m, 0, &c) == MED_OK);
    int32_t joints = 0, parts = 0, rows = 0, influences = 0;
    co_doc_skin_counts(saved(m).get(), &joints, &parts, &rows, &influences);
    CHECK(joints == 1 && parts == 1 && rows == 1 && influences == 1);  // files know nothing of it any more
    CHECK(med_restore(m, with.get(), nullptr, &c) == MED_OK);
    co_doc_skin_counts(saved(m).get(), &joints, &parts, &rows, &influences);
    CHECK(joints == 2 && rows == 2 && influences == 3);
}

void bind_paint_mirror() {
    current = "bind, paint, mirror";
    const Model model(med_create(0));
    med_model* const m = model.get();
    const int32_t parts[] = {add_shape(m, "arm_l", MED_CUBE, {1, 1, 1}, {2, 0, 0}), add_shape(m, "arm_r", MED_CUBE, {1, 1, 1}, {-2, 0, 0}),
                             add_shape(m, "body", MED_CUBE)};
    med_change c{};
    CHECK(med_weights_bind(m, parts, 3, nullptr, 0, 2, 0.05f, 0, &c) == MED_ERR_ARG && why() == "Auto weights need at least one bone");
    put(m, bone("bone_l", nullptr, {2, 0, 0}, {0, 0, 0}, {0, 0, 0}, {0, 1, 0}));
    put(m, bone("bone_r", nullptr, {-2, 0, 0}, {0, 0, 0}, {0, 0, 0}, {0, 1, 0}));
    CHECK(med_weights_bind(m, parts, 1, nullptr, 0, 0, 0.05f, 0, &c) == 24);
    CHECK(weights_at(m, parts[0], 0) == (std::map<std::string, float>{{"bone_l", 1.0f}}));
    CHECK(med_weighted_vertices(m, parts[1]) == 0);
    // From one part onto the other, with the bones' names swapped.
    CHECK(med_weights_mirror(m, parts, 3, 0, 1, 0.01f, &c) == 36);  // and one half of the body, which has none
    CHECK(weights_at(m, parts[1], 0) == (std::map<std::string, float>{{"bone_r", 1.0f}}));
    CHECK(med_weighted_vertices(m, parts[2]) == 0);
    // The whole of a joint: of its own part a vertex without weights has all.
    CHECK(med_weights_of(m, parts[2], "body") == 24);
    const float* f = nullptr;
    CHECK(med_floats(m, &f) == 24 && f[0] == 1);
    CHECK(med_weights_of(m, parts[2], "bone_l") == 24 && med_floats(m, &f) == 24 && f[0] == 0);
    // A dab on what shows.
    const float corner[] = {0.5f, 0.5f, 0.5f};
    const int32_t painted = med_weights_paint(m, parts, 3, corner, 0.1f, "bone_l", CR_PAINT_ADD, 0.5f, &c);
    CHECK(painted == 3 && (c.flags & MED_WEIGHTS));  // three corners in one place
    CHECK(med_weights_of(m, parts[2], "body") == 24 && med_floats(m, &f) == 24 && std::count_if(f, f + 24, [](float w) { return w < 1; }) == 3);
    med_part_show(m, parts[2], 0, &c);
    CHECK(med_weights_paint(m, parts, 3, corner, 0.1f, "bone_l", CR_PAINT_ADD, 0.5f, &c) == 0);
    CHECK(med_weights_prune(m, parts, 3, 0.6f, &c) >= 0 && med_weights_normalize(m, parts, 3, &c) >= 0);
    CHECK(med_weights_clear(m, parts, 1, &c) == 24 && med_weighted_vertices(m, parts[0]) == 0 && med_weighted_vertices(m, parts[1]) == 24);
}

// ---- Shape keys and groups --------------------------------------------------------------------------------------------------------

void groups() {
    current = "groups";
    Two t;
    med_model* const m = t.m.get();
    med_change c{};
    CHECK(med_group_add(m, " Skin ", &c) == 0 && (c.flags & MED_KEYS) && group_name(m, 0) == "Skin");
    const int32_t three[] = {0, 1, 2}, last[] = {2}, second[] = {1};
    CHECK(med_group_assign(m, 0, t.a, three, nullptr, 0.5f, 3, &c) == 3);
    CHECK(med_group_assign(m, med_group_find(m, "skin"), t.a, last, nullptr, 2, 1, &c) == 1);  // at most 1, instead of what it had
    CHECK((members(m, "Skin", "a") == std::map<int32_t, float>{{0, 0.5f}, {1, 0.5f}, {2, 1.0f}}));
    med_members rows{};
    CHECK(med_group_members(m, 0, 0, &rows) == MED_OK && std::string(rows.part) == "a" && rows.count == 3 && rows.vertices[2] == 2 && rows.weights[1] == 0.5f);
    CHECK(med_group_members(m, 0, 1, &rows) == MED_ERR_RANGE && med_group_members(m, 1, 0, &rows) == MED_ERR_RANGE);
    CHECK(med_group_unassign(m, 0, t.a, second, 1, &c) == 1 && members(m, "Skin", "a").size() == 2);
    CHECK(med_group_rename(m, 0, "Torso", &c) == MED_OK && med_group_find(m, "Skin") == MED_NONE);
    CHECK(med_group_add(m, "torso", &c) == MED_ERR_ARG && why() == "a vertex group named 'torso' exists" && med_group_count(m) == 1);
    CHECK(med_group_add(m, "  ", &c) == MED_ERR_ARG && why() == "a vertex group needs a name");
    CHECK(med_group_add(m, "Two", &c) == 1 && med_group_move(m, 1, 0, &c) == MED_OK && group_name(m, 0) == "Two" && group_name(m, 1) == "Torso");
    CHECK(med_group_unassign(m, 1, t.a, nullptr, 0, &c) == 2 && members(m, "Torso", "a").empty());
    CHECK(med_group_remove(m, 0, &c) == MED_OK && med_group_count(m) == 1 && med_group_remove(m, 4, &c) == MED_ERR_RANGE);
}

void keys() {
    current = "keys";
    Two t;
    med_model* const m = t.m.get();
    med_change c{};
    CHECK(med_key_add(m, "Smile", 0, 0, 1, &c) == 0 && med_key_add(m, "morph:Frown", 0, -1, 1, &c) == 1);
    const int32_t one[] = {1}, more[] = {1, 3, 4};
    const float up[] = {0, 1, 0}, others[] = {0, 2, 0, 0, 0, 1, 0, 0, 0};
    CHECK(med_key_set(m, 0, t.a, one, up, nullptr, 1, 0, &c) == MED_OK);
    CHECK(med_key_set(m, 0, t.a, more, others, nullptr, 3, 1, &c) == MED_OK);  // the first is another one now, and what moves nothing is left out
    CHECK((moves(m, "Smile", "a") == std::map<int32_t, Vec>{{1, {0, 2, 0}}, {3, {0, 0, 1}}}));
    med_moves rows{};
    CHECK(med_key_moves(m, 0, 0, &rows) == MED_OK && std::string(rows.part) == "a" && rows.count == 2 && rows.vertices[1] == 3 && rows.moves[1] == 2 && !rows.normals);
    CHECK(med_key_moves(m, 1, 0, &rows) == MED_ERR_RANGE && med_key_moves(m, 0, -1, &rows) == MED_ERR_RANGE);
    CHECK(med_key_limit(m, 1, 0.5f, -1, 2, &c) == MED_OK && med_key_move(m, 1, 0, &c) == MED_OK && key_name(m, 0) == "Frown");
    med_key k{};
    CHECK(med_key_at(m, 0, &k) == MED_OK && k.value == 0.5f && k.low == -1 && k.high == 2 && k.rows == 0);
    CHECK(med_key_at(m, 1, &k) == MED_OK && k.rows == 2 && k.parts == 1);
    CHECK(med_key_limit(m, 0, 0, 3, 2, &c) == MED_ERR_ARG && why() == "min 3.0 is above max 2.0");
    CHECK(med_key_limit(m, 0, 0, 0, 11, &c) == MED_ERR_ARG && why() == "the range is limited to -10.0 .. 10.0");
    CHECK(med_key_add(m, "Basis", 0, 0, 1, &c) == MED_ERR_ARG && why() == "'Basis' is the mesh itself, not a shape key");
    CHECK(med_key_add(m, "smile", 0, 0, 1, &c) == MED_ERR_ARG && why() == "a shape key named 'Smile' exists");
    CHECK(med_key_rename(m, 1, "SMILE", &c) == MED_OK && med_key_rename(m, 1, "frown", &c) == MED_ERR_ARG && key_name(m, 1) == "SMILE");
    CHECK(med_key_remove(m, 0, &c) == MED_OK && med_key_count(m) == 1);

    // For drawing: on every corner of the mesh that stands for the vertex.
    const Own<cr_morphs> targets(med_key_targets(m));
    const Own<co_mesh> mesh(med_derived(m));
    const void* p = nullptr;
    CHECK(targets && cr_morphs_vertex_count(targets.get()) == co_mesh_array(mesh.get(), CO_MESH_A_CORNER_POSITIONS, &p) / 3);
}

void rows_follow() {
    current = "rows follow";
    Two t;
    med_model* const m = t.m.get();
    med_change c{};
    med_key_add(m, "Lift", 0, 0, 1, &c);
    const int32_t tip[] = {4, 5}, first[] = {0};
    const float up[] = {0, 1, 0}, along[] = {1, 0, 0};
    med_key_set(m, 0, t.a, tip + 1, up, nullptr, 1, 0, &c);
    med_key_set(m, 0, t.b, first, along, nullptr, 1, 0, &c);
    med_group_add(m, "Tip", &c);
    med_group_assign(m, 0, t.a, tip, nullptr, 0.25f, 2, &c);
    // A new vertex beside the last one that comes first, so that all have another number.
    Strip other = t.strip_a;
    other.xyz.insert(other.xyz.begin(), {2.05f, 1.02f, 0});
    other.uv.insert(other.uv.begin(), 2, 0.0f);
    for (int32_t& i : other.indices) ++i;
    CHECK(med_part_set_geometry(m, t.a, std::array{other.geometry()}.data(), &c) == MED_OK && (c.flags & MED_KEYS));
    CHECK((moves(m, "Lift", "a") == std::map<int32_t, Vec>{{0, {0, 1, 0}}, {6, {0, 1, 0}}}));
    CHECK((members(m, "Tip", "a") == std::map<int32_t, float>{{0, 0.25f}, {5, 0.25f}, {6, 0.25f}}));
    // Moving a vertex, then giving the part another: from where they are now.
    const float far[] = {2, 9, 0};
    CHECK(med_part_move_vertex(m, t.a, 6, far, &c) == 1);
    CHECK(med_part_remove(m, t.b, &c) == MED_OK && moves(m, "Lift", "b").empty() && med_key_count(m) == 1);
}

void rows_follow_edits_of_the_mesh() {
    current = "rows follow the mesh";
    const Model model(med_create(0));
    med_model* const m = model.get();
    const int32_t cube = add_shape(m, "cube", MED_CUBE);
    med_change c{};
    med_group_add(m, "top", &c);
    const void* p = nullptr;
    const int64_t n = med_array(m, MED_POSITIONS, &p) / 3;
    std::vector<int32_t> top;
    for (int32_t v = 0; v < n; ++v) {
        if (static_cast<const float*>(p)[v * 3 + 1] > 0) top.push_back(v);
    }
    CHECK(top.size() == 4);
    CHECK(med_part_vertices(m, top.data(), 4) == 12);  // three corners each
    std::vector<int32_t> own;
    for (const std::vector<int32_t> pairs = results(m); int32_t v : pairs) own.push_back(v);
    std::vector<int32_t> vertices;
    for (size_t i = 1; i < own.size(); i += 2) vertices.push_back(own[i]);
    CHECK(med_group_assign(m, 0, cube, vertices.data(), nullptr, 1, static_cast<int32_t>(vertices.size()), &c) == 12);
    CHECK(med_group_vertices(m, 0) == 4 && results(m) == top);
    const Own<med_snapshot> before(med_capture(m));
    // The top is raised: its new corners are in the group, too.
    med_part part{};
    med_part_at(m, cube, &part);
    int32_t face = -1;
    CHECK(med_face_outlines(m) > 0);
    const float* outlines = nullptr;
    med_floats(m, &outlines);
    const std::vector<int32_t> starts = results(m);
    for (int32_t f = 0; f < part.face_count; ++f) {
        const float* const o = outlines + starts[static_cast<size_t>(f)];
        if (o[1] > 0 && o[4] > 0 && o[7] > 0 && o[10] > 0) face = f;
    }
    CHECK(med_extrude_faces(m, &face, 1, 0.5f, &c) == 1 && (c.flags & MED_KEYS));
    CHECK(med_group_vertices(m, 0) == 8);
    const Own<med_snapshot> after(med_capture(m));
    CHECK(med_restore(m, before.get(), nullptr, &c) == MED_OK && (c.flags & MED_KEYS) && med_group_vertices(m, 0) == 4);
    CHECK(med_same_snapshot(before.get(), after.get()) == 0);
    CHECK(med_restore(m, after.get(), nullptr, &c) == MED_OK && med_group_vertices(m, 0) == 8);
    // Hidden with it: the faces with all their corners in the group.
    const Own<co_mesh> mesh(med_derived(m));
    const int64_t indices = co_mesh_array(mesh.get(), CO_MESH_A_TRI_INDICES, &p);
    const Own<co_mask_plan> mask(med_group_mask(m, static_cast<const int32_t*>(p), static_cast<int32_t>(indices), nullptr));
    CHECK(mask != nullptr);
}

void capture() {
    current = "capture";
    Two t;
    med_model* const m = t.m.get();
    med_change c{};
    // Twice the size and moved: half a unit of the part is one of the model.
    const float to[] = {0, 0, 0, 3, 0, 0, 0, 0, 0, 2, 2, 2};
    med_parts_transform(m, &t.a, to, 1, &c);
    CHECK(med_key_capture(m, "Raise", 0, &c) == MED_ERR_ARG && why() == "no capture running: begin one first");
    CHECK(med_key_begin(m) == MED_OK && med_key_begun(m) == 1);
    const float moved[] = {2, 0.5f, 0};
    CHECK(med_part_move_vertex(m, t.a, 4, moved, &c) == 1);
    CHECK(med_key_capture(m, "Raise", 0, &c) == 0 && med_key_begun(m) == 0 && (c.flags & MED_KEYS) && (c.flags & MED_BAKED));
    CHECK((moves(m, "Raise", "a") == std::map<int32_t, Vec>{{4, {0, 1, 0}}}));
    med_geometry g{};
    CHECK(med_part_geometry(m, t.a, &g) == MED_OK && std::equal(g.positions, g.positions + 18, t.strip_a.xyz.begin()));  // back again
    med_key_begin(m);
    CHECK(med_key_capture(m, "Nothing", 0, &c) == MED_ERR_ARG && why() == "no vertex moved since the capture began" && med_key_begun(m) == 1);
    med_key_cancel(m);
    CHECK(med_key_begun(m) == 0 && med_key_count(m) == 1);
    med_key_begin(m);
    Strip more(3, 0);
    med_part_set_geometry(m, t.a, std::array{more.geometry()}.data(), &c);
    CHECK(med_key_capture(m, "Other", 0, &c) == MED_ERR_ARG &&
          why() == "part 'a' changed its vertex count since the capture began; shape keys record vertex moves only");
}

// ---- Undo and files -------------------------------------------------------------------------------------------------------------------

void undo() {
    current = "undo";
    Two t;
    med_model* const m = t.m.get();
    med_change c{};
    const Own<med_snapshot> empty(med_capture(m));
    put(m, plain("arm"));
    const co_attachment s = socket("s", "grip", {0, 1, 0});
    med_socket_put(m, &s, &c);
    med_bone_bind(m, 0, t.b, &c);
    med_weights_bind(m, &t.a, 1, nullptr, 0, 2, 0, 0, &c);
    med_key_add(m, "Key", 0, 0, 1, &c);
    med_group_add(m, "Group", &c);
    const Own<med_snapshot> full(med_capture(m)), again(med_capture(m));
    CHECK(med_same_snapshot(full.get(), again.get()) == 1 && med_same_snapshot(full.get(), empty.get()) == 0);
    CHECK(med_restore(m, empty.get(), nullptr, &c) == MED_OK);
    CHECK((c.flags & MED_BONES) && (c.flags & MED_WEIGHTS) && (c.flags & MED_KEYS));
    CHECK(med_bone_count(m) == 0 && med_socket_count(m) == 0 && med_weighted_vertices(m, t.a) == 0 && med_key_count(m) == 0 && med_group_count(m) == 0);
    med_part b{};
    CHECK(med_part_at(m, t.b, &b) == MED_OK && b.parent == nullptr);
    CHECK(med_restore(m, full.get(), nullptr, &c) == MED_OK);
    const Own<med_snapshot> back(med_capture(m));
    CHECK(med_same_snapshot(full.get(), back.get()) == 1);
    CHECK(med_part_at(m, t.b, &b) == MED_OK && b.parent == std::string("arm"));
    // The same bone once more, or a joint that only got a number: nothing to undo.
    co_bone arm{};
    CHECK(med_bone_at(m, 0, &arm) == MED_OK && med_bone_put(m, &arm, &c) == 0);
    med_weights_mirror(m, &t.b, 1, 0, 1, 0.01f, &c);
    const Own<med_snapshot> same(med_capture(m));
    CHECK(med_same_snapshot(full.get(), same.get()) == 1);
}

void files() {
    current = "files";
    Two t;
    med_model* const m = t.m.get();
    med_change c{};
    put(m, bone("arm", "a", {1, 2, 3}, {4, 5, 6}, {7, 8, 9}, {0, 1, 0}));
    co_attachment s = socket("s", "grip", {0, 1, 0});
    s.parent_part_id = s.parent_part_name = "b";
    med_socket_put(m, &s, &c);
    med_weights_bind(m, &t.a, 1, nullptr, 0, 2, 0, 0, &c);
    med_key_add(m, "Key", 0.25f, 0, 1, &c);
    const int32_t v = 1;
    const float move[] = {0, 0, 1}, normal[] = {0, 1, 0};
    med_key_set(m, 0, t.b, &v, move, normal, 1, 0, &c);
    med_group_add(m, "Empty", &c);
    med_group_add(m, "Group", &c);
    med_group_assign(m, 1, t.a, &v, nullptr, 0.5f, 1, &c);
    const auto d = saved(m);
    const Own<med_snapshot> before(med_capture(m));
    CHECK(med_rig_load(m, d.get(), &c) == MED_OK);
    const Own<med_snapshot> after(med_capture(m));
    CHECK(med_same_snapshot(before.get(), after.get()) == 1);
    // Rows of parts the model has not are left out, keys and groups stay.
    med_part_remove(m, t.a, &c);
    CHECK(med_rig_load(m, d.get(), &c) == MED_OK);
    CHECK(med_group_count(m) == 2 && members(m, "Group", "a").empty() && moves(m, "Key", "b").size() == 1);
    CHECK(med_rig_load(m, nullptr, &c) == MED_ERR_ARG && med_rig_save(m, nullptr) == MED_ERR_ARG);
}

}  // namespace

int main() {
    CHECK(med_abi_version() == MED_ABI_VERSION);
    chains();
    circles_are_cut();
    bone_list();
    parts_and_bones();
    sockets();
    mirrored_names();
    weights_follow();
    weights_of_a_bone_that_goes();
    bind_paint_mirror();
    groups();
    keys();
    rows_follow();
    rows_follow_edits_of_the_mesh();
    capture();
    undo();
    files();
    if (failures == 0) std::printf("model_rig: PASSED\n");
    return failures == 0 ? 0 : 1;
}
