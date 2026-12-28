#include "editor_mesh_test.hpp"

#include "model/mesh_selection.hpp"

#include "mason/model_edit.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace mesh_test {

namespace {

using Id = std::int32_t;
using EdgeEnd = std::array<Id, 2>;

Id edge_of_face(const MeshDocument& d, Id face, std::size_t corner) {
    const auto slots = d.derived<Id>(CO_MESH_A_FACE_SLOTS);
    if (face < 0 || static_cast<std::size_t>(face) >= slots.size()) return -1;
    const Id slot = slots[static_cast<std::size_t>(face)];
    if (slot < 0) return -1;
    const auto offsets = d.derived<Id>(CO_MESH_A_LOOP_OFFSETS);
    const auto edges = d.derived<Id>(CO_MESH_A_CORNER_EDGES);
    const auto at = static_cast<std::size_t>(offsets[static_cast<std::size_t>(slot)]) + corner;
    return at < edges.size() ? edges[at] : -1;
}

Id second_cube_edge(const MeshDocument& d, EdgeEnd& wanted) {
    const auto xyz = d.derived<float>(CO_MESH_A_VERTEX_POSITIONS);
    const auto edges = d.derived<Id>(CO_MESH_A_EDGE_VERTICES);
    for (std::size_t e = 0; e < edges.size() / 2; ++e) {
        Id a = edges[e * 2], b = edges[e * 2 + 1];
        if (xyz[static_cast<std::size_t>(a) * 3] > 2.0f && xyz[static_cast<std::size_t>(b) * 3] > 2.0f) {
            if (a > b) std::swap(a, b);
            wanted = {a, b};
            return static_cast<Id>(e);
        }
    }
    return -1;
}

std::vector<Id> face_vertices(const MeshDocument& d, Id face) {
    const auto slots = d.derived<Id>(CO_MESH_A_FACE_SLOTS);
    if (face < 0 || static_cast<std::size_t>(face) >= slots.size()) return {};
    const Id slot = slots[static_cast<std::size_t>(face)];
    if (slot < 0) return {};
    const auto offsets = d.derived<Id>(CO_MESH_A_LOOP_OFFSETS);
    const auto loops = d.derived<Id>(CO_MESH_A_LOOP_VERTICES);
    const auto first = static_cast<std::size_t>(offsets[static_cast<std::size_t>(slot)]);
    const auto last = static_cast<std::size_t>(offsets[static_cast<std::size_t>(slot) + 1]);
    std::vector<Id> out;
    for (std::size_t c = first; c < last; ++c) out.push_back(loops[c]);
    std::sort(out.begin(), out.end());
    return out;
}

bool move_selection_part(MeshDocument& d, Id part, float x) {
    return d.edit("Move selection part", [&](auto& e) {
        med_part p{};
        e.check(med_part_at(e.model(), part, &p));
        const float to[12] = {p.origin[0], p.origin[1], p.origin[2], x, p.position[1], p.position[2], 0, 0, 0, 1, 1, 1};
        e.check(med_parts_transform(e.model(), &part, to, 1, e.change()));
    });
}

}  // namespace

void selection() {
    const auto d = cubes(2);
    MeshSelection s;
    CHECK(s.mode() == MeshMode::none && s.empty());
    s.set_mode(MeshMode::vertices);
    s.choose(*d, {2, 0, 1});
    CHECK(s.chosen() == (std::vector<Id>{2, 0, 1}));
    CHECK(s.has(0) && !s.has(99));
    s.choose(*d, {0}, true);
    CHECK(s.chosen() == (std::vector<Id>{2, 1, 0}));
    const auto version = s.version();
    s.choose(*d, {0}, true);
    CHECK(s.version() == version);
    s.toggle(*d, 1);
    CHECK(s.chosen() == (std::vector<Id>{2, 0}));
    s.toggle(*d, 1);
    CHECK(s.chosen() == (std::vector<Id>{2, 0, 1}));
    const auto before_invalid = s.version();
    s.toggle(*d, 99);
    s.choose(*d, {99}, true);
    CHECK(s.version() == before_invalid);
    s.choose(*d, {0, 0, 2}, true);
    CHECK(s.chosen() == (std::vector<Id>{1, 0, 2}));
    auto unique = s.chosen();
    std::sort(unique.begin(), unique.end());
    CHECK(std::adjacent_find(unique.begin(), unique.end()) == unique.end());

    s.set_mode(MeshMode::edges);
    CHECK(s.empty() && s.edge_ends().empty());
    const auto same_mode = s.version();
    s.set_mode(MeshMode::edges);
    CHECK(s.version() == same_mode);
    s.choose(*d, {0, 1});
    CHECK(s.chosen() == (std::vector<Id>{0, 1}) && s.edge_ends().size() == 2);
    const auto edge_array = d->derived<Id>(CO_MESH_A_EDGE_VERTICES);
    for (std::size_t i = 0; i < s.chosen().size(); ++i) {
        const auto at = static_cast<std::size_t>(s.chosen()[i]) * 2;
        const EdgeEnd want{std::min(edge_array[at], edge_array[at + 1]), std::max(edge_array[at], edge_array[at + 1])};
        CHECK(s.edge_ends()[i] == want);
    }
    s.set_mode(MeshMode::faces);
    CHECK(s.empty() && s.edge_ends().empty());
    s.set_mode(MeshMode::none);
    s.choose(*d, {0});
    s.toggle(*d, 0);
    s.choose_all(*d);
    CHECK(s.empty());

    s.set_mode(MeshMode::vertices);
    s.choose(*d, {0, 1, 2});
    const auto before_noop = s.version();
    s.choose(*d, {99}, true);
    s.toggle(*d, 99);
    CHECK(s.version() == before_noop);
    s.choose(*d, {1}, true);
    CHECK(s.chosen() == (std::vector<Id>{0, 2, 1}) && s.version() != before_noop);
    const auto before_clear = s.version();
    s.clear();
    CHECK(s.empty() && s.version() != before_clear);
    const auto after_clear = s.version();
    s.clear();
    CHECK(s.version() == after_clear);

    s.set_mode(MeshMode::vertices);
    s.choose_all(*d);
    CHECK(s.chosen().size() == 16);
    s.set_mode(MeshMode::edges);
    s.choose_all(*d);
    CHECK(s.chosen().size() == 24 && s.edge_ends().size() == 24);
    s.set_mode(MeshMode::faces);
    s.choose_all(*d);
    CHECK(s.chosen().size() == 12 && s.vertices(*d).size() == 16);

    s.set_mode(MeshMode::edges);
    s.choose_loop(*d, 0, -1, true, false);
    CHECK(s.chosen().size() == 4 && s.chosen().back() == 0);
    const auto loop_before = s.chosen();
    const auto loop_version = s.version();
    s.choose_loop(*d, -1, -1, false, false);
    CHECK(s.chosen() == loop_before && s.version() == loop_version);

    // Along the edges: a cube's corners have three, so there it ends at once. An extruded face leaves four at each corner of its old outline.
    s.choose_loop(*d, 0, -1, false, false);
    CHECK(s.chosen() == (std::vector<Id>{0}));
    {
        const auto tall = cubes(1);
        const auto outline = face_vertices(*tall, 0);
        const Id edge = edge_of_face(*tall, 0, 0);
        const auto ends = tall->derived<Id>(CO_MESH_A_EDGE_VERTICES);
        const Id a = ends[static_cast<std::size_t>(edge) * 2], b = ends[static_cast<std::size_t>(edge) * 2 + 1];
        CHECK(tall->edit("Extrude", [&](auto& e) {
            const Id face = 0;
            e.check(med_extrude_faces(e.model(), &face, 1, 0.5f, e.change()));
        }));
        MeshSelection along;
        along.set_mode(MeshMode::edges);
        along.choose_loop(*tall, co_mesh_find_edge(tall->derived(), a, b), -1, false, false);
        CHECK(along.chosen().size() == 4 && along.vertices(*tall) == outline);
    }

    const auto face_ids = d->derived<Id>(CO_MESH_A_FACE_IDS);
    const Id first_face = face_ids[0];
    const Id face_edge = edge_of_face(*d, first_face, 0);
    CHECK(face_edge >= 0);
    s.set_mode(MeshMode::faces);
    s.choose_loop(*d, face_edge, first_face, false, false);
    CHECK(s.chosen().size() == 4 && s.chosen().back() == first_face);
    const auto expected_face_vertices = face_vertices(*d, first_face);
    CHECK(expected_face_vertices.size() == 4);
    s.choose(*d, {first_face});
    CHECK(s.vertices(*d) == expected_face_vertices);

    Eye eye;
    eye.width = 100.0f;
    eye.height = 100.0f;
    const Mat4 placed = identity();
    const std::array<float, 2> all_from{-1000.0f, -1000.0f}, all_to{1000.0f, 1000.0f};
    s.set_mode(MeshMode::vertices);
    s.choose_box(*d, eye, placed, all_from, all_to, false);
    CHECK(s.chosen().size() == d->derived<float>(CO_MESH_A_VERTEX_POSITIONS).size() / 3);
    s.set_mode(MeshMode::edges);
    s.choose_box(*d, eye, placed, all_from, all_to, false);
    CHECK(s.chosen().size() == d->derived<Id>(CO_MESH_A_EDGE_VERTICES).size() / 2);
    s.set_mode(MeshMode::faces);
    s.choose_box(*d, eye, placed, all_from, all_to, false);
    CHECK(s.chosen().size() == face_ids.size());

    s.set_mode(MeshMode::vertices);
    s.choose_box(*d, eye, placed, all_to, all_from, false);
    CHECK(s.chosen().size() == d->derived<float>(CO_MESH_A_VERTEX_POSITIONS).size() / 3);
    s.choose(*d, {0});
    const auto kept = s.chosen();
    s.choose_box(*d, eye, placed, {0.0f, 0.0f}, {1.0f, 1.0f}, false);
    CHECK(s.empty());
    s.choose(*d, {0});
    s.choose_box(*d, eye, placed, {0.0f, 0.0f}, {1.0f, 1.0f}, true);
    CHECK(s.chosen() == kept);
    const Id border_vertex = vertex_at(*d, {0.5f, 0.5f, 0.5f});
    CHECK(border_vertex >= 0);
    s.choose_box(*d, eye, placed, {75.0f, 25.0f}, {75.0f, 25.0f}, false);
    CHECK(s.has(border_vertex));

    Eye away;
    away.width = 100.0f;
    away.height = 100.0f;
    away.view = look_at({0.0f, 0.0f, 10.0f}, {0.0f, 0.0f, 20.0f}, {0.0f, 1.0f, 0.0f});
    away.projection = perspective(1.0f, 1.0f, 0.1f, 100.0f);
    for (const MeshMode mode : {MeshMode::vertices, MeshMode::edges, MeshMode::faces}) {
        s.set_mode(mode);
        s.choose(*d, {0});
        s.choose_box(*d, away, placed, all_from, all_to, false);
        CHECK(s.empty());
    }

    {
        const auto edited = cubes(2);
        MeshSelection edges, vertices, faces;
        EdgeEnd wanted{};
        const Id second_edge = second_cube_edge(*edited, wanted);
        CHECK(second_edge >= 0);
        edges.set_mode(MeshMode::edges);
        edges.choose(*edited, {second_edge});
        vertices.set_mode(MeshMode::vertices);
        vertices.choose(*edited, {wanted[0], wanted[1]});
        faces.set_mode(MeshMode::faces);
        faces.choose_all(*edited);
        const auto old_faces = faces.chosen();
        const auto current_face_ids = edited->derived<Id>(CO_MESH_A_FACE_IDS);
        const Id extrude = current_face_ids[0];
        CHECK(edited->edit("Selection extrusion", [&](auto& e) {
            e.check(med_extrude_faces(e.model(), &extrude, 1, 0.5f, e.change()));
        }));
        edges.follow(*edited);
        vertices.follow(*edited);
        faces.follow(*edited);
        const Id current_edge = co_mesh_find_edge(edited->derived(), wanted[0], wanted[1]);
        CHECK(current_edge >= 0);
        CHECK(edges.chosen() == (std::vector<Id>{current_edge}));
        CHECK(edges.edge_ends() == (std::vector<EdgeEnd>{wanted}));
        CHECK(vertices.chosen() == (std::vector<Id>{wanted[0], wanted[1]}));
        // The first cube's six keep their ids; the second cube's come four later now.
        std::vector<Id> expected_faces = old_faces;
        for (Id& face : expected_faces) face += face >= 6 ? 4 : 0;
        CHECK(faces.chosen() == expected_faces);
        CHECK(edited->history().undo());
        faces.follow(*edited);
        CHECK(faces.chosen() == old_faces);
        CHECK(edited->history().redo());
        const auto after_extrude = edited->derived<Id>(CO_MESH_A_FACE_IDS);
        const Id remove = after_extrude[0];
        faces.choose(*edited, {remove});
        CHECK(edited->edit("Selection delete", [&](auto& e) { e.check(med_delete_face(e.model(), remove, e.change())); }));
        faces.follow(*edited);
        CHECK(faces.empty());
    }

    {
        const auto edited = cubes(2);
        MeshSelection vertices, faces;
        vertices.set_mode(MeshMode::vertices);
        vertices.choose(*edited, {0});
        faces.set_mode(MeshMode::faces);
        const Id face = edited->derived<Id>(CO_MESH_A_FACE_IDS)[0];
        faces.choose(*edited, {face});
        CHECK(move_selection_part(*edited, 1, 5.0f));
        vertices.follow(*edited);
        faces.follow(*edited);
        CHECK(vertices.empty());
        CHECK(faces.chosen() == (std::vector<Id>{face}));
        const auto vertex_version = vertices.version(), face_version = faces.version();
        vertices.follow(*edited);
        faces.follow(*edited);
        CHECK(vertices.version() == vertex_version && faces.version() == face_version);
    }
}

}  // namespace mesh_test
