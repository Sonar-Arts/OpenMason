// Loading a model (mml_*, OpenMason #196): what a caller can rely on, what is refused, and that the models of a game still load as they
// did in 2026-12, when it had been compared with the Java loader it replaced: fixtures/model_load/digests.txt. The argument "record" writes
// them anew; find out why they changed before you do.

#include "mason/model_load.h"

#include "cenda/model_shading.h"
#include "omformat/zip_archive.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <map>
#include <set>
#include <span>
#include <string>
#include <string_view>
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

// A strip of quads along x, each a face; parts and materials come from the test.
struct Doc {
    co_doc* d = co_doc_create();
    Doc(const Doc&) = delete;
    Doc& operator=(const Doc&) = delete;
    explicit Doc(int quads) {
        std::vector<float> v;
        std::vector<std::int32_t> indices, faces;
        for (int x = 0; x <= quads; ++x) {
            for (const float y : {0.f, 1.f}) v.insert(v.end(), {static_cast<float>(x), y, 0.f});
        }
        for (int q = 0; q < quads; ++q) {
            const int a = q * 2;
            indices.insert(indices.end(), {a, a + 2, a + 3, a, a + 3, a + 1});
            faces.insert(faces.end(), {q, q});
        }
        co_doc_mesh_set_array(d, CO_MESH_VERTICES, v.data(), static_cast<std::int64_t>(v.size()));
        co_doc_mesh_set_array(d, CO_MESH_INDICES, indices.data(), static_cast<std::int64_t>(indices.size()));
        co_doc_mesh_set_array(d, CO_MESH_TRIANGLE_FACE_IDS, faces.data(), static_cast<std::int64_t>(faces.size()));
    }
    ~Doc() { co_doc_destroy(d); }
};

struct Model {
    mml_model* m;
    mml_mesh mesh{};
    explicit Model(const Doc& doc, std::uint32_t flags = 0) : m(mml_load(doc.d, flags)) {
        if (m) mml_mesh_get(m, &mesh);
    }
    Model(const Model&) = delete;
    Model& operator=(const Model&) = delete;
    ~Model() { mml_destroy(m); }
};

co_part part(const char* id, const char* parent, int first_vertex, int vertices, int first_face, int faces) {
    co_part p{};
    p.id = p.name = id;
    p.parent_id = parent;
    p.scale[0] = p.scale[1] = p.scale[2] = 1;
    p.vertex_start = first_vertex;
    p.vertex_count = vertices;
    p.face_start = first_face;
    p.face_count = faces;
    p.visible = 1;
    return p;
}

void without_parts() {
    const Doc doc(2);
    co_doc_set_string(doc.d, CO_FIELD_OBJECT_NAME, "strip");
    const Model model(doc);
    CHECK(model.m && model.mesh.part_count == 1 && model.mesh.joint_count == 1 && model.mesh.face_count == 2);
    if (!model.m) return;
    const char *const *ids = nullptr, *const *names = nullptr;
    const cr_joint_desc* const joints = mml_joints(model.m, &ids, &names);
    CHECK(joints[0].parent == -1 && joints[0].flags == CR_JOINT_HAS_GEOMETRY);
    CHECK(std::string_view(ids[0]) == "synthetic:root" && std::string_view(names[0]) == "strip");
    CHECK(!model.mesh.has_uvs && model.mesh.uvs[0] == 0 && !model.mesh.normals);
    CHECK(model.mesh.low[0] == 0 && model.mesh.high[0] == 2 && model.mesh.high[1] == 1);
    CHECK(model.mesh.influence_count == model.mesh.vertex_count && model.mesh.influences[1] == 65535);
}

void a_shared_vertex_is_doubled() {
    const Doc doc(2);
    const co_part parts[] = {part("a", nullptr, 0, 4, 0, 1), part("b", "a", 4, 2, 1, 1)};
    co_doc_parts_set(doc.d, parts, 2);
    const Model model(doc);
    CHECK(model.m && model.mesh.vertex_count == 8);  // 6 and the edge between them
    if (!model.m) return;
    for (int i = 0; i < model.mesh.index_count; ++i) CHECK(model.mesh.parts[model.mesh.indices[i]] == (i < 6 ? 0 : 1));
    CHECK(model.mesh.positions[6 * 3] == 1 && model.mesh.positions[7 * 3] == 1);
    CHECK(mml_joints(model.m, nullptr, nullptr)[1].parent == 0);
}

void materials() {
    const Doc doc(4);
    const co_face_mapping mappings[] = {{2, 9, 0, 0, 1, 1, 0, 0}, {0, 7, 0, 0, 1, 1, 0, 0}, {1, 8, 0, 0, 1, 1, 0, 0}, {0, 8, 0, 0, 1, 1, 0, 0}};
    co_doc_face_mappings_set(doc.d, mappings, 4);
    const co_material looks[] = {{"red", nullptr, nullptr, 8, 0, -1, 1, {1, 0, 0, 1}}, {"nothing", nullptr, nullptr, 9, 0, -1, 0, {}},
                                 {"unused", nullptr, nullptr, 7, 0, -1, 1, {0, 1, 0, 1}}};
    co_doc_materials_set(doc.d, looks, 3);
    {
        const Model model(doc);
        CHECK(model.m && model.mesh.material_count == 1);
        if (!model.m) return;
        mml_material m{};
        CHECK(mml_material_get(model.m, 0, &m) == 0 && m.id == 8 && m.has_color && m.color[0] == 1 && m.color[1] == 0);
        CHECK(m.width == 1 && m.height == 1 && m.rgba[0] == 255);
        CHECK(mml_material_get(model.m, 1, &m) != 0);
        const std::int32_t material[] = {8, 8, 9, MML_OWN_TEXTURE}, lit[] = {1, 1, 0, 0};  // of two mappings the last one counts
        for (int f = 0; f < 4; ++f) CHECK(model.mesh.faces[f].material == material[f] && model.mesh.faces[f].lit == lit[f]);
    }
    const Model bare(doc, MML_BARE);
    CHECK(bare.m && bare.mesh.material_count == 2);
    if (!bare.m) return;
    for (int f = 0; f < 4; ++f) CHECK(bare.mesh.faces[f].material == (f < 2 ? 8 : MML_OWN_TEXTURE) && bare.mesh.faces[f].lit);
}

void what_is_built_changes_hands_once() {
    const Doc doc(1);
    const Model model(doc);
    cr_rig* const rig = model.m ? mml_take_rig(model.m) : nullptr;
    CHECK(rig && !mml_take_rig(model.m));
    cr_rig_destroy(rig);
    CHECK(!mml_take_morphs(model.m) && !mml_take_groups(model.m));
}

void sockets() {
    const Doc doc(2);
    const co_part parts[] = {part("body", nullptr, 0, 4, 0, 1), part("arm", nullptr, 4, 2, 1, 1)};
    co_doc_parts_set(doc.d, parts, 2);
    const co_attachment points[] = {{"1", "Grip", "arm", nullptr, {1, 2, 3}, {0, 90, 0}, {1, 1, 1}, 0},
                                    {"2", "grip", "body", nullptr, {}, {}, {1, 1, 1}, 0},
                                    {"3", "lost", "gone", nullptr, {}, {}, {1, 1, 1}, 0},
                                    {"4", "Lost", nullptr, nullptr, {}, {}, {1, 1, 1}, 0},
                                    {"5", "top", nullptr, "body", {}, {}, {1, 1, 1}, 0},
                                    {"6", "root", nullptr, nullptr, {}, {}, {2, 2, 2}, 0}};
    co_doc_attachments_set(doc.d, points, 6);
    const Model model(doc);
    CHECK(model.m && mml_socket_count(model.m) == 6);
    if (!model.m) return;
    mml_socket s{};
    CHECK(mml_socket_get(model.m, 0, &s) == 0 && std::string_view(s.name) == "Grip" && std::string_view(s.joint_id) == "arm");
    CHECK(!s.joint_name && s.pos[2] == 3 && s.rot_deg[1] == 90 && s.scale[0] == 1);
    CHECK(mml_socket_get(model.m, 6, &s) == -1);

    cr_sockets* const set = mml_sockets(model.m);
    CHECK(set && cr_sockets_count(set) == 3);  // the first of a name, and none without its joint - nor the one it hides
    const auto joint = [&](const char* name) {
        std::int32_t j = -7;
        cr_sockets_get(set, cr_sockets_find(set, name), nullptr, &j, nullptr, nullptr);
        return j;
    };
    CHECK(joint("grip") == 1 && joint("top") == 0 && joint("root") == CR_SOCKET_ROOT && cr_sockets_find(set, "lost") == -1);
    cr_sockets_destroy(set);
}

// Parts first, then the bones; a part may hang under a bone, and a bone that only weights use moves something too.
void the_skeleton() {
    const Doc doc(2);
    const co_part parts[] = {part("body", nullptr, 0, 4, 0, 1), part("arm", "spine", 4, 2, 1, 1)};
    co_doc_parts_set(doc.d, parts, 2);
    const co_bone spine{"spine", "spine", "body", {}, {0, 1, 0}, {}, {0, 1, 0}};
    co_doc_bones_set(doc.d, &spine, 1);
    {
        const Model model(doc);
        CHECK(model.m && model.mesh.joint_count == 3 && model.mesh.part_count == 2);
        if (!model.m) return;
        const cr_joint_desc* const joints = mml_joints(model.m, nullptr, nullptr);
        CHECK(joints[0].parent == -1 && joints[1].parent == 2 && joints[2].parent == 0);
        CHECK(joints[1].kind == CR_JOINT_PART && joints[2].kind == CR_JOINT_BONE);
        CHECK(joints[1].flags == CR_JOINT_HAS_GEOMETRY && joints[2].flags == 0);
        const cr_rig* const rig = mml_rig(model.m);
        CHECK(cr_rig_find(rig, "SPINE") == 2 && cr_rig_find(rig, "missing") == -1);
        float world[48], child[48];
        CHECK(cr_rig_rest_world(rig, world, child) == CR_OK);
        CHECK(world[2 * 16 + 13] == 1 && child[2 * 16 + 13] == 2 && world[16 + 13] == 2);  // the arm sits at the spine's tail
    }
    const char* const joint_ids[] = {"body", "spine"};
    const char* const part_ids[] = {"body"};
    const std::int32_t part_rows[] = {0, 1}, vertices[] = {3}, offsets[] = {0, 2}, joints[] = {1, 0};
    const float weights[] = {3, 1};
    CHECK(co_doc_skin_set(doc.d, 2, joint_ids, 1, part_ids, part_rows, vertices, offsets, joints, weights) == CO_OK);
    const Model model(doc);
    CHECK(model.m && mml_joints(model.m, nullptr, nullptr)[2].flags == CR_JOINT_HAS_GEOMETRY);
    if (!model.m) return;
    CHECK(model.mesh.influence_count == model.mesh.vertex_count + 1);
    const std::uint32_t* const r = model.mesh.skin_ranges;
    const std::uint16_t* const w = model.mesh.influences;
    CHECK(r[0] == 0 && r[1] == 1 && w[0] == 0 && w[1] == 65535);  // with its part
    CHECK(r[6] == 3 && r[7] == 2 && w[6] == 2 && w[7] == 49151 && w[8] == 0 && w[7] + w[9] == 65535);
}

void a_circle_is_cut() {
    const Doc doc(2);
    const co_part parts[] = {part("a", "b", 0, 4, 0, 1), part("b", "a", 4, 2, 1, 1)};
    co_doc_parts_set(doc.d, parts, 2);
    const Model model(doc);
    CHECK(model.m && (cr_rig_flags(mml_rig(model.m)) & CR_RIG_CYCLE_BROKEN) != 0);
}

// Part "a" is a square; "b" is a triangle of its own and one that borrows a's vertex 2, which becomes vertex 8.
void shirt(const Doc& doc) {
    const float xyz[] = {0, 0, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0, 2, 0, 0, 3, 0, 0, 3, 1, 0, 2, 1, 0};
    const std::int32_t indices[] = {0, 1, 2, 0, 2, 3, 4, 5, 6, 4, 6, 2}, faces[] = {0, 0, 1, 1};
    co_doc_mesh_set_array(doc.d, CO_MESH_VERTICES, xyz, 24);
    co_doc_mesh_set_array(doc.d, CO_MESH_INDICES, indices, 12);
    co_doc_mesh_set_array(doc.d, CO_MESH_TRIANGLE_FACE_IDS, faces, 4);
    const co_part parts[] = {part("a", nullptr, 0, 4, 0, 1), part("b", nullptr, 4, 4, 1, 1)};
    co_doc_parts_set(doc.d, parts, 2);
}

void shape_keys_follow_a_doubled_vertex() {
    const Doc doc(1);
    shirt(doc);
    {
        const Model plain(doc);
        CHECK(plain.m && !mml_morphs(plain.m) && !mml_groups(plain.m) && cr_rig_morph_count(mml_rig(plain.m)) == 0);
        if (!plain.m) return;
        const std::int32_t want[] = {0, 1, 2, 0, 2, 3, 4, 5, 6, 4, 6, 8};
        CHECK(std::ranges::equal(std::span(plain.mesh.indices, static_cast<std::size_t>(plain.mesh.index_count)), want));
    }
    const char *const name = "bulge", *const part_id = "a";
    const float params[] = {0, 0, 1}, delta[] = {0, 0, 1};
    const std::int32_t one[] = {0, 1}, vertex = 2;
    CHECK(co_doc_morphs_set(doc.d, 1, &name, params, one, &part_id, nullptr, one, &vertex, delta, nullptr) == CO_OK);
    const Model model(doc);
    CHECK(model.m && model.mesh.vertex_count == 9 && mml_morphs(model.m));
    if (!model.m || !mml_morphs(model.m)) return;
    const cr_morphs* const keys = mml_morphs(model.m);
    CHECK(cr_morphs_vertex_count(keys) == 9 && cr_morphs_target_count(keys) == 1);
    CHECK(std::string_view(cr_morphs_target_name(keys, 0)) == "bulge");
    std::int32_t rows[4]{};
    CHECK(cr_morphs_target_rows(keys, 0, rows, nullptr, nullptr, 4) == 2 && rows[0] == 2 && rows[1] == 8);
    CHECK(cr_rig_morph_count(mml_rig(model.m)) == 1);  // they are the rig's channels
    const float weight = 1;
    std::vector<float> moved(27);
    CHECK(cr_morph_apply(keys, &weight, 1, model.mesh.positions, nullptr, moved.data(), nullptr) == CR_OK);
    CHECK(moved[2 * 3 + 2] == 1 && moved[8 * 3 + 2] == 1 && moved[1 * 3 + 2] == 0);
}

using Triangles = std::set<std::array<std::int32_t, 3>>;

Triangles just(std::initializer_list<std::array<std::int32_t, 3>> triangles) { return triangles; }

Triangles triangles(const mml_mesh& mesh, std::int32_t first, std::int32_t count) {
    Triangles out;
    for (std::int32_t i = first; i < first + count; i += 3) out.insert({mesh.indices[i], mesh.indices[i + 1], mesh.indices[i + 2]});
    return out;
}

void groups_hide_whole_triangles() {
    const Doc doc(1);
    shirt(doc);
    const char* const names[] = {"covered_shirt", "face"};
    const char* const part_ids[] = {"a", "b"};
    const std::int32_t group_parts[] = {0, 1, 2}, part_rows[] = {0, 4, 7}, vertices[] = {0, 1, 2, 3, 0, 1, 2};
    const float weights[] = {1, 1, 1, 1, 1, 1, 1};
    CHECK(co_doc_vertex_groups_set(doc.d, 2, names, group_parts, part_ids, part_rows, vertices, weights) == CO_OK);
    const Model model(doc);
    const co_mask_plan* const groups = model.m ? mml_groups(model.m) : nullptr;
    CHECK(groups != nullptr);
    if (!groups) return;
    CHECK(co_mask_group_find(groups, "covered_shirt") == 0 && co_mask_group_find(groups, "face") == 1);
    // Triangles moved inside their part alone: a face's indices are still its own.
    CHECK(triangles(model.mesh, 0, 6) == just({{0, 1, 2}, {0, 2, 3}}));
    CHECK(triangles(model.mesh, 6, 6) == just({{4, 5, 6}, {4, 6, 8}}));
    const auto drawn = [&](std::uint64_t hide, std::uint64_t keep) {
        co_mask_range r[8];
        const std::int32_t n = co_mask_ranges(groups, &hide, 1, &keep, 1, 0, r, 8);
        CHECK(n >= 0 && n <= 8);
        Triangles out;
        std::int32_t indices = 0;
        for (std::int32_t i = 0; i < n; ++i) {
            out.merge(triangles(model.mesh, r[i].first, r[i].count));
            indices += r[i].count;
        }
        CHECK(indices == static_cast<std::int32_t>(out.size()) * 3);  // none twice
        return out;
    };
    // The triangle at the hem has a corner in the shirt's group, by way of vertex 2, and stays: no gap.
    CHECK(drawn(1, 0) == just({{4, 5, 6}, {4, 6, 8}}));
    CHECK(drawn(2, 0) == just({{0, 1, 2}, {0, 2, 3}, {4, 6, 8}}));
    CHECK(drawn(3, 0) == just({{4, 6, 8}}));
    CHECK(drawn(0, 2) == just({{4, 5, 6}}));  // what Blender's Mask modifier keeps
    CHECK(drawn(0, 0).size() == 4);
}

// A cube from -1 to 1 with corners of their own for each side: +X, -X, +Y, -Y, +Z, -Z.
void normals() {
    const float xyz[] = {1,  -1, -1, 1,  1,  -1, 1,  1,  1,  1,  -1, 1,  -1, -1, 1,  -1, 1,  1,  -1, 1,  -1, -1, -1, -1,
                         -1, 1,  -1, -1, 1,  1,  1,  1,  1,  1,  1,  -1, -1, -1, 1,  -1, -1, -1, 1,  -1, -1, 1,  -1, 1,
                         1,  -1, 1,  1,  1,  1,  -1, 1,  1,  -1, -1, 1,  -1, -1, -1, -1, 1,  -1, 1,  1,  -1, 1,  -1, -1};
    std::vector<std::int32_t> indices, faces;
    for (std::int32_t f = 0; f < 6; ++f) {
        for (const std::int32_t c : {0, 1, 2, 0, 2, 3}) indices.push_back(f * 4 + c);
        faces.insert(faces.end(), {f, f});
    }
    const Doc doc(1);
    co_doc_mesh_set_array(doc.d, CO_MESH_VERTICES, xyz, 72);
    co_doc_mesh_set_array(doc.d, CO_MESH_INDICES, indices.data(), 36);
    co_doc_mesh_set_array(doc.d, CO_MESH_TRIANGLE_FACE_IDS, faces.data(), 12);
    const co_part body = part("body", nullptr, 0, 24, 0, 6);
    co_doc_parts_set(doc.d, &body, 1);

    const auto flat = [&] {
        const Model model(doc);
        return model.m && !model.mesh.normals;
    };
    CHECK(flat());  // the document does not say, as before there was shading
    const std::uint32_t none = 0, all = 0b111111, one = 1;
    const float angle = 30;
    co_doc_shading_set_smooth(doc.d, &none, 1);
    co_doc_shading_set_auto_smooth(doc.d, &angle);
    CHECK(flat());
    co_doc_shading_set_auto_smooth(doc.d, nullptr);

    co_doc_shading_set_smooth(doc.d, &all, 1);
    {
        const Model model(doc);
        CHECK(model.m && model.mesh.vertex_count == 24 && model.mesh.normals);
        if (!model.m || !model.mesh.normals) return;
        std::vector<float> want_xyz(72), n(72);
        std::vector<std::int16_t> want(48);
        CHECK(co_doc_compute_normals(doc.d, want_xyz.data(), want.data()) == CO_OK);
        CHECK(std::equal(want.begin(), want.end(), model.mesh.normals));
        co_oct_decode(model.mesh.normals, n.data(), 24);
        for (std::size_t i = 0; i < 72; ++i) CHECK(std::fabs(n[i] - xyz[i] / std::sqrt(3.f)) < 1e-3f);  // the diagonals
    }
    // +X alone: its fans end at its edges, and every corner of the others is marked flat.
    co_doc_shading_set_smooth(doc.d, &one, 1);
    const Model model(doc);
    CHECK(model.m && model.mesh.normals);
    if (!model.m || !model.mesh.normals) return;
    for (int v = 0; v < 24; ++v) {
        CHECK((model.mesh.normals[v * 2] == INT16_MIN && model.mesh.normals[v * 2 + 1] == INT16_MIN) == (v >= 4));
    }
    float n[12];
    co_oct_decode(model.mesh.normals, n, 4);
    for (int c = 0; c < 12; ++c) CHECK(std::fabs(n[c] - (c % 3 == 0 ? 1.f : 0.f)) < 1e-6f);
}

void a_box_round_a_pose() {
    const Doc doc(2);
    const co_part parts[] = {part("a", nullptr, 0, 4, 0, 1), part("b", nullptr, 4, 2, 1, 1)};
    co_doc_parts_set(doc.d, parts, 2);
    const Model model(doc);
    CHECK(model.m && mml_rig(model.m) && !mml_morphs(model.m) && !mml_groups(model.m));
    if (!model.m) return;
    float joints[32]{}, low[3], high[3];
    for (const int j : {0, 1}) {
        for (const int d : {0, 5, 10, 15}) joints[j * 16 + d] = 1;
    }
    CHECK(mml_posed_box(model.m, joints, 2, low, high) == 0 && low[0] == 0 && high[0] == 2 && high[1] == 1);
    joints[16 + 13] = 5;  // b up by 5
    CHECK(mml_posed_box(model.m, joints, 2, low, high) == 0 && low[1] == 0 && high[1] == 6 && high[2] == 0);
    std::vector<float> posed(static_cast<std::size_t>(model.mesh.vertex_count) * 3);
    CHECK(mml_posed_vertices(model.m, joints, 2, posed.data()) == 0 && posed[1] == 0 && posed[4 * 3 + 1] == 5);  // vertex 4 is b's own
    CHECK(mml_posed_vertices(model.m, joints, 2, nullptr) == -1);
    CHECK(mml_posed_box(model.m, joints, 1, low, high) == -1 && std::string_view(mml_last_error()).contains("another rig"));
    CHECK(mml_posed_box(model.m, nullptr, 2, low, high) == -1);
}

void refused() {
    const auto refuses = [](const Doc& doc, const char* why) {
        const Model model(doc);
        return !model.m && std::string_view(mml_last_error()).contains(why);
    };
    CHECK(!mml_load(nullptr, 0));
    const std::uint8_t nonsense[] = {1, 2, 3};
    CHECK(!mml_read(nonsense, 3, 0) && *mml_last_error() && !mml_read(nullptr, 0, 0));
    CHECK(refuses(Doc(0), "no mesh"));
    {
        const Doc doc(1);
        const std::int32_t indices[] = {0, 1, 4};
        co_doc_mesh_set_array(doc.d, CO_MESH_INDICES, indices, 3);
        CHECK(refuses(doc, "do not fit"));
    }
    {
        const Doc doc(1);
        const std::int32_t faces[] = {0, 0, 0};
        co_doc_mesh_set_array(doc.d, CO_MESH_TRIANGLE_FACE_IDS, faces, 3);
        CHECK(refuses(doc, "faces do not fit"));
    }
    {
        const Doc doc(1);
        const co_face_mapping mapping{0, 1, 0, 0, 1, 1, 0, 0};
        const co_material look{"broken", "material_1.png", nullptr, 1, 0, -1, 0, {}};
        const std::uint8_t png[] = {1, 2, 3};
        co_doc_face_mappings_set(doc.d, &mapping, 1);
        co_doc_materials_set(doc.d, &look, 1);
        co_doc_entry_set(doc.d, CO_ENTRIES_IMAGES, "material_1.png", png, 3);
        CHECK(refuses(doc, "'broken' cannot be read"));
    }
}

// --- The models of a game ------------------------------------------------------------------------------------------

namespace fs = std::filesystem;
namespace om = cenda::omformat;

struct Digest {  // FNV-1a
    std::uint64_t h = 0xCBF29CE484222325u;
    void bytes(const void* data, std::size_t n) {
        for (const auto* p = static_cast<const unsigned char*>(data); n-- > 0; ++p) h = (h ^ *p) * 0x100000001B3u;
    }
    template <typename T>
    void all(const T* data, int n) {
        bytes(&n, sizeof n);
        if (data) bytes(data, sizeof(T) * static_cast<std::size_t>(n));
    }
};

std::string digest(const std::vector<std::byte>& omo) {
    mml_model* const model = mml_read(reinterpret_cast<const std::uint8_t*>(omo.data()), static_cast<std::int64_t>(omo.size()), 0);
    std::string out = "does not load";
    mml_mesh m{};
    if (model && mml_mesh_get(model, &m) == 0) {
        Digest d;
        d.all(m.positions, m.vertex_count * 3);
        d.all(m.uvs, m.vertex_count * 2);
        d.all(m.indices, m.index_count);
        d.all(m.normals, m.normals ? m.vertex_count * 2 : 0);
        d.all(m.parts, m.vertex_count);
        d.all(m.skin_ranges, m.vertex_count * 2);
        d.all(m.influences, m.influence_count * 2);
        std::uint32_t next = 0;  // the skin: a range for each vertex, one after the other, whose weights add up to exactly 1
        bool whole = true;
        for (int v = 0; v < m.vertex_count; ++v) {
            const std::uint32_t first = m.skin_ranges[v * 2], count = m.skin_ranges[v * 2 + 1];
            std::uint32_t sum = 0;
            for (std::uint32_t k = first; k < first + count; ++k) sum += m.influences[k * 2 + 1];
            whole = whole && first == next && count >= 1 && sum == 65535;
            next = first + count;
        }
        CHECK(whole && next == static_cast<std::uint32_t>(m.influence_count));
        d.all(m.faces, m.face_count);
        for (int i = 0; i < m.material_count; ++i) {
            mml_material look{};
            CHECK(mml_material_get(model, i, &look) == 0);
            d.all(&look.id, 1);
            d.all(look.rgba, look.width * look.height * 4);
            d.all(look.color, 4);
        }
        char text[64];
        std::snprintf(text, sizeof text, "%016llx %d %d", static_cast<unsigned long long>(d.h), m.vertex_count, m.joint_count);
        out = text;
    }
    mml_destroy(model);
    return out;
}

void the_models_of_a_game(bool record) {
    const fs::path kept = MASON_MODEL_DIGESTS;
    std::map<std::string, std::string> was, is;
    {
        std::ifstream in(kept);
        for (std::string line; std::getline(in, line);) {
            if (const auto at = line.find('='); at != std::string::npos) was[line.substr(0, at)] = line.substr(at + 1);
        }
    }
    const fs::path root = CENDA_FIXTURES_ROOT;
    for (const auto& f : fs::recursive_directory_iterator(root)) {
        const auto type = f.path().extension();
        if (type != ".sbe" && type != ".sbo") continue;
        std::ifstream in(f.path(), std::ios::binary);
        const std::vector<char> raw((std::istreambuf_iterator<char>(in)), {});
        for (const om::ZipEntry& e : om::read_zip(std::as_bytes(std::span(raw)))) {
            if (!e.name.ends_with(".omo")) continue;
            is[f.path().lexically_relative(root).generic_string() + "!" + e.name] = digest(e.data);
        }
    }
    if (record) {
        fs::create_directories(kept.parent_path());
        std::ofstream out(kept, std::ios::binary);
        for (const auto& [name, what] : is) out << name << '=' << what << '\n';
        return;
    }
    CHECK(is.size() > 90 && is.size() == was.size());
    for (const auto& [name, what] : is) {
        if (was[name] == what) continue;
#if !defined(__linux__) || !defined(__x86_64__)
        // Normals and weights may round differently: only how many vertices and joints there are.
        if (const auto counts = [](const std::string& d) { return d.substr(std::min(d.size(), d.find(' '))); }; counts(was[name]) == counts(what)) continue;
#endif
        std::fprintf(stderr, "%s: %s, was %s\n", name.c_str(), what.c_str(), was[name].c_str());
        ++failures;
    }
    std::printf("%zu models\n", is.size());
}

}  // namespace

int main(int argc, char** argv) {
    the_models_of_a_game(argc > 1 && std::string_view(argv[1]) == "record");
    CHECK(mml_abi_version() == MML_ABI_VERSION);
    without_parts();
    a_shared_vertex_is_doubled();
    materials();
    what_is_built_changes_hands_once();
    sockets();
    the_skeleton();
    a_circle_is_cut();
    shape_keys_follow_a_doubled_vertex();
    groups_hide_whole_triangles();
    normals();
    a_box_round_a_pose();
    refused();
    if (failures == 0) std::puts("model_load: ok");
    return failures == 0 ? 0 : 1;
}
