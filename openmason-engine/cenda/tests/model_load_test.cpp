// Loading a model (mml_*, OpenMason #196): what a caller can rely on and what is refused. That it makes the same of a game's models as
// the Java loader did is EntityModelLoaderParityTest's.

#include "mason/model_load.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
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

void refused() {
    const auto refuses = [](const Doc& doc, const char* why) {
        const Model model(doc);
        return !model.m && std::string_view(mml_last_error()).contains(why);
    };
    CHECK(!mml_load(nullptr, 0));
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

}  // namespace

int main() {
    CHECK(mml_abi_version() == MML_ABI_VERSION);
    without_parts();
    a_shared_vertex_is_doubled();
    materials();
    what_is_built_changes_hands_once();
    refused();
    if (failures == 0) std::puts("model_load: ok");
    return failures == 0 ? 0 : 1;
}
