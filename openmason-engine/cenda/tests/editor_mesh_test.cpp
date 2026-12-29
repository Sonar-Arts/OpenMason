// editor_meshes ctest (OpenMason #205): models as something to edit, without a window. Here the file and its undo history.
#include "editor_mesh_test.hpp"

#include "core/files.hpp"
#include "model/model_asset.hpp"

#include <algorithm>
#include <filesystem>

namespace mesh_test {

namespace {

// An empty .omo of the size of one block: it opens as a cube.
std::string block() {
    const Handle<co_doc, co_doc_destroy> doc(co_doc_create());
    co_doc_set_string(doc.get(), CO_FIELD_OBJECT_NAME, "Block");
    const Handle<co_bytes, co_bytes_destroy> bytes(co_doc_write(doc.get()));
    return {reinterpret_cast<const char*>(co_bytes_data(bytes.get())), static_cast<std::size_t>(co_bytes_size(bytes.get()))};
}

void add_cube(MeshDocument::Edit& e, const char* id, float x) {
    const float size[3] = {1, 1, 1};
    med_geometry g{};
    e.check(med_shape(MED_CUBE, size, &g));
    med_part p{};
    p.id = p.name = id;
    p.position[0] = x;
    std::fill_n(p.scale, 3, 1.f);
    p.visible = 1;
    e.check(med_part_add(e.model(), &p, &g, e.change()));
}

bool extrude(MeshDocument& d, std::int32_t face) {
    return d.edit("Extrude", [&](auto& e) { e.check(med_extrude_faces(e.model(), &face, 1, 0.5f, e.change())); });
}

bool move_part(MeshDocument& d, std::int32_t part, float x) {
    return d.edit("Move", [&](auto& e) {
        med_part p{};
        e.check(med_part_at(e.model(), part, &p));
        const float to[12] = {p.origin[0], p.origin[1], p.origin[2], x, p.position[1], p.position[2], 0, 0, 0, 1, 1, 1};
        e.check(med_parts_transform(e.model(), &part, to, 1, e.change()));
    });
}

void history() {
    const auto d = cubes(2);
    CHECK(d->state()->faces == 12 && d->state()->vertices == 16 && d->state()->edges == 24 && !d->unsaved());
    CHECK(extrude(*d, 2) && d->state()->faces == 16 && d->unsaved() && d->history().undo_label() == "Extrude");
    CHECK(d->state()->part_of_face(15) == 1 && d->state()->part_of_face(9) == 0 && d->state()->part("b") == 1);
    const auto changes = d->take_changes();
    CHECK((changes.flags & MED_DERIVED) && !d->take_changes().flags);

    // The issue's own case: a part moved afterwards, saved and opened again.
    CHECK(move_part(*d, 1, 5) && d->state()->faces == 16);
    const MeshDocument again("Again", d->bytes(), counted_ids());
    CHECK(again.state()->faces == 16 && again.state()->parts.size() == 2 && again.state()->parts[0].face_count == 10 && again.state()->parts[1].placed[3] == 5);

    CHECK(d->history().undo() && d->history().undo() && !d->history().can_undo() && d->state()->faces == 12 && !d->unsaved());
    CHECK(d->history().redo() && d->history().redo() && d->state()->faces == 16 && d->state()->parts[1].placed[3] == 5);

    // Nothing done is no step, and what is refused leaves nothing behind.
    const auto before = d->revision();
    CHECK(!d->edit("Nothing", [](auto&) {}) && d->history().undo_label() == "Move" && d->revision() > before);
    bool threw = false;
    try {
        d->edit("Broken", [](auto& e) {
            const std::int32_t face = 0;
            e.check(med_extrude_faces(e.model(), &face, 1, 1, e.change()));
            e.check(med_part_show(e.model(), 99, 0, e.change()));
        });
    } catch (const std::runtime_error&) {
        threw = true;
    }
    CHECK(threw && d->state()->faces == 16 && d->history().undo_label() == "Move");
}

void drags() {
    const auto d = cubes(2);
    const std::int32_t v = vertex_at(*d, {0.5f, 0.5f, 0.5f});
    CHECK(v >= 0);
    const auto pull = [&](float y) {
        d->go_on([&](auto& e) {
            const float to[3] = {0.5f, y, 0.5f};
            e.check(med_move_vertices(e.model(), &v, to, 1, e.change()));
        });
    };
    d->take_changes();  // of its opening
    d->begin("Pull");
    pull(1);
    pull(2);
    const auto changes = d->take_changes();
    CHECK(d->busy() && (changes.flags & MED_MOVED) && !(changes.flags & MED_DERIVED) && !changes.moved.empty());
    d->cancel();
    CHECK(!d->busy() && !d->unsaved() && vertex_at(*d, {0.5f, 0.5f, 0.5f}) == v && !d->history().can_undo());

    d->begin("Pull");
    pull(2);
    d->go_on([&](auto& e) {
        e.check(med_commit(e.model(), e.change()));
        e.check(med_parts_take_vertices(e.model(), &v, 1));
    });
    CHECK(d->end() && d->history().undo_label() == "Pull");
    CHECK(move_part(*d, 1, 7) && vertex_at(*d, {0.5f, 2, 0.5f}) >= 0);

    // Undone in the middle of the next one: that is gone, and the step before it, too.
    d->begin("Pull");
    pull(3);
    CHECK(d->history().undo() && !d->busy() && !d->end() && d->state()->parts[1].placed[3] == 3);
}

// A hidden part keeps its geometry in the file (the Java editor lost it), and the model goes on as before.
void hidden_parts() {
    const auto d = cubes(2);
    CHECK(d->edit("Hide", [](auto& e) { e.check(med_part_show(e.model(), 0, 0, e.change())); }) && d->state()->faces == 6);
    const MeshDocument again("Again", d->bytes(), counted_ids());
    CHECK(d->state()->faces == 6 && again.state()->parts.size() == 2 && !again.state()->parts[0].visible && again.state()->parts[0].vertices == 24);
    const std::int32_t v = vertex_at(*d, {2.5f, 0.5f, 0.5f});
    d->begin("Pull");
    d->go_on([&](auto& e) {
        const float to[3] = {2.5f, 3, 0.5f};
        e.check(med_move_vertices(e.model(), &v, to, 1, e.change()));
    });
    CHECK(vertex_at(*d, {2.5f, 3, 0.5f}) == v);
    d->cancel();

    // A face with UVs of its own keeps them through being hidden, saved, opened and shown; one that was mapped anew keeps that.
    const auto uvs = [](const MeshDocument& of, std::int32_t face) {
        std::vector<float> out;
        const auto slots = of.derived<std::int32_t>(CO_MESH_A_CORNER_FACES), ids = of.derived<std::int32_t>(CO_MESH_A_FACE_IDS);
        const auto all = of.derived<float>(CO_MESH_A_CORNER_UVS);
        for (std::size_t c = 0; c < slots.size(); ++c) {
            if (ids[static_cast<std::size_t>(slots[c])] == face) out.insert(out.end(), {all[c * 2], all[c * 2 + 1]});
        }
        return out;
    };
    const auto t = cubes(2);
    t->edit("Texture", [](auto& e) {
        med_geometry g{};
        e.check(med_part_geometry(e.model(), 0, &g));
        std::vector<float> own(g.uvs, g.uvs + g.vertex_count * 2);
        for (std::size_t i = 0; i < own.size(); ++i) own[i] = own[i] * 0.37f + 0.01f * static_cast<float>(i % 7);
        g.uvs = own.data();
        e.check(med_part_set_geometry(e.model(), 0, &g, e.change()));
        const med_material paint{.id = 101, .texture = 0, .layer = 0, .emissive = 0, .tint = 0xFFFFFFFFu, .has_base = 0, .base = {}, .name = "Paint"};
        e.check(med_set_material(e.model(), &paint));
        const std::int32_t faces[] = {0, 1}, materials[] = {101, 101};
        e.check(med_map_whole(e.model(), faces, materials, 2));
        e.check(med_adopt_authored_uvs(e.model(), 2.5e-4f));
        e.check(med_derive(e.model(), e.change()));
    });
    const std::vector<float> own = uvs(*t, 0);
    t->edit("Map", [](auto& e) {
        const co_face_mapping map{.face_id = 1, .material_id = 101, .u0 = 0.25f, .v0 = 0.25f, .u1 = 0.5f, .v1 = 0.75f, .uv_rotation_degrees = 90, .auto_resize = 0};
        const std::int32_t flags = 0;
        e.check(med_map_faces(e.model(), &map, &flags, 1));
        e.check(med_derive(e.model(), e.change()));
    });
    const std::vector<float> mapped = uvs(*t, 1);
    CHECK(own.size() == 8 && mapped.size() == 8);
    const auto show = [](MeshDocument& of, bool on) {
        of.edit("Show", [&](auto& e) { e.check(med_part_show(e.model(), 0, on ? 1 : 0, e.change())); });
    };
    show(*t, false);
    MeshDocument kept("Kept", t->bytes(), counted_ids());
    show(kept, true);
    CHECK(uvs(kept, 0) == own && uvs(kept, 1) == mapped);
    show(kept, false);
    MeshDocument twice("Twice", kept.bytes(), counted_ids());
    show(twice, true);
    CHECK(uvs(twice, 0) == own && uvs(twice, 1) == mapped);
}

// Files of a game: opened, unchanged to the byte; changed and written, they show the same.
void game_files() {
    int models = 0;
    for (const auto& entry : fs::recursive_directory_iterator(fs::path(MASON_EDITOR_FIXTURES))) {
        // Not the recordings: their turned parts go through their matrix and back, which costs the last digit. replay() has those.
        const fs::path folder = entry.path().parent_path().filename();
        if (entry.path().extension() != ".omo" || folder == "meshes" || folder == "rigging") continue;
        ++models;
        const MeshDocument d(entry.path(), counted_ids());
        CHECK(d.bytes() == read_file(entry.path()));
        const std::string written = write_mesh(d.file());
        const MeshDocument again("Again", written, counted_ids());
        CHECK(again.state()->faces == d.state()->faces && again.state()->triangles == d.state()->triangles && again.state()->parts.size() == d.state()->parts.size());
        const ModelAsset was = load_model(*read_file(entry.path()), Bare::yes), is = load_model(written, Bare::yes);
        CHECK(was.indices.size() == is.indices.size() && was.bones.size() == is.bones.size() && was.sockets.size() == is.sockets.size() && was.materials.size() == is.materials.size());
        CHECK(was.influences.empty() == is.influences.empty() && !was.morphs == !is.morphs && !was.groups == !is.groups);
        for (std::size_t c = 0; c < 3; ++c) CHECK(std::abs(was.low[c] - is.low[c]) < 1e-4f && std::abs(was.high[c] - is.high[c]) < 1e-4f);
        CHECK(write_mesh(again.file()) == written);  // and from then on nothing changes
    }
    CHECK(models > 0);
}

}  // namespace

std::unique_ptr<MeshDocument> cubes(int count) {
    MeshDocument d("Cubes", block(), counted_ids());
    d.edit("Cubes", [&](auto& e) {
        for (int i = 0; i < count; ++i) add_cube(e, std::string(1, static_cast<char>('a' + i)).c_str(), static_cast<float>(i) * 3);
        e.check(med_part_remove(e.model(), 0, e.change()));
    });
    return std::make_unique<MeshDocument>("Cubes", d.bytes(), counted_ids());
}

void files() {
    history();
    drags();
    hidden_parts();
    game_files();
}

}  // namespace mesh_test

int main() {
    mesh_test::files();
    mesh_test::selection();
    mesh_test::tools();
    mesh_test::imports();
    mesh_test::replay();
    mesh_test::faces();
    if (mesh_test::failures == 0) std::printf("editor_meshes: ok\n");
    return mesh_test::failures == 0 ? 0 : 1;
}
