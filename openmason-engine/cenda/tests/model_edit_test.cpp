// model_edit ctest (OpenMason #6): the model editing core (mason/model_edit.h).
//   - Edits recorded from the Java core it replaced, digest by digest (fixtures/model_edit).
//   - After each of them the face-id contract: one id, one simple polygon; ids never come back.
//   - What the recording does not hold: bare operations, errors, topology walks, winding, shapes, merging by place,
//     palettes, snapshots, deferral, the life of a derived mesh.

#include "mason/model_edit.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <memory>
#include <random>
#include <set>
#include <sstream>
#include <string>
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

struct Destroy {
    void operator()(med_model* m) const { med_destroy(m); }
    void operator()(med_snapshot* s) const { med_snapshot_destroy(s); }
    void operator()(co_mesh* m) const { co_mesh_destroy(m); }
};
using Model = std::unique_ptr<med_model, Destroy>;
using Snapshot = std::unique_ptr<med_snapshot, Destroy>;
using Mesh = std::unique_ptr<co_mesh, Destroy>;

Model model(int32_t flags = 0) { return Model(med_create(flags)); }

template <typename T>
std::vector<T> array(med_model* m, int32_t which) {
    const void* p = nullptr;
    const int64_t n = med_array(m, which, &p);
    return n <= 0 ? std::vector<T>() : std::vector<T>(static_cast<const T*>(p), static_cast<const T*>(p) + n);
}
template <typename T>
std::vector<T> array(const co_mesh* m, int32_t which) {
    const void* p = nullptr;
    const int64_t n = m != nullptr ? co_mesh_array(m, which, &p) : 0;
    return n <= 0 ? std::vector<T>() : std::vector<T>(static_cast<const T*>(p), static_cast<const T*>(p) + n);
}
std::vector<int32_t> results(med_model* m) {
    const int32_t* p = nullptr;
    const int64_t n = med_results(m, &p);
    return {p, p + n};
}

med_part part(const char* id, const char* name, std::array<float, 3> origin = {0, 0, 0}) {
    med_part p{};
    p.id = id;
    p.name = name;
    std::copy(origin.begin(), origin.end(), p.origin);
    std::fill_n(p.scale, 3, 1.0f);
    p.visible = 1;
    return p;
}

int32_t add_shape(med_model* m, const char* id, int32_t shape, std::array<float, 3> size = {1, 1, 1},
                  std::array<float, 3> origin = {0, 0, 0}, const char* name = "part") {
    med_geometry g{};
    CHECK(med_shape(shape, size.data(), &g) == MED_OK);
    const med_part p = part(id, name, origin);
    return med_part_add(m, &p, &g, nullptr);
}

// ---- The recording --------------------------------------------------------------------------------------------------------------

struct Digest {
    uint64_t h = 0xcbf29ce484222325u;
    void word(int32_t v) {
        for (int i = 0; i < 4; ++i) {
            h ^= (static_cast<uint32_t>(v) >> (8 * i)) & 0xffu;
            h *= 0x100000001b3u;
        }
    }
    void words(const std::vector<int32_t>& v) {
        word(static_cast<int32_t>(v.size()));
        for (int32_t x : v) word(x);
    }
    void words(const std::vector<float>& v) {
        word(static_cast<int32_t>(v.size()));
        for (float x : v) word(x != x ? 0x7fc00000 : std::bit_cast<int32_t>(x));
    }
};

// `corners`: the render corners as drawn, which run ahead of the derived mesh while it waits for a commit.
uint64_t digest(med_model* m) {
    Digest d;
    const Mesh mesh(med_derived(m));
    d.words(array<float>(m, MED_POSITIONS));
    d.words(array<float>(mesh.get(), CO_MESH_A_CORNER_POSITIONS));
    d.words(array<float>(mesh.get(), CO_MESH_A_CORNER_UVS));
    d.words(array<int32_t>(mesh.get(), CO_MESH_A_TRI_INDICES));
    d.words(array<int32_t>(mesh.get(), CO_MESH_A_TRI_FACE_IDS));
    const int32_t n = med_mappings(m, nullptr, nullptr, 0);
    std::vector<co_face_mapping> maps(static_cast<size_t>(n));
    std::vector<int32_t> flags(static_cast<size_t>(n));
    med_mappings(m, maps.data(), flags.data(), n);
    d.word(n);
    for (size_t i = 0; i < maps.size(); ++i) {
        d.word(maps[i].face_id);
        d.word(maps[i].material_id);
        d.words(std::vector<float>{maps[i].u0, maps[i].v0, maps[i].u1, maps[i].v1});
        d.word(maps[i].uv_rotation_degrees);
        d.word(maps[i].auto_resize);
        d.word(flags[i]);
    }
    for (int32_t i = 0; i < med_part_count(m); ++i) {
        med_part p{};
        med_geometry g{};
        CHECK(med_part_at(m, i, &p) == MED_OK && med_part_geometry(m, i, &g) == MED_OK);
        d.words(std::vector<int32_t>{p.vertex_start, p.vertex_count, p.index_start, p.index_count, p.face_start, p.face_count});
        d.words(std::vector<float>(g.positions, g.positions + g.vertex_count * 3));
    }
    return d.h;
}

// One face id is one simple polygon, cut into two triangles less than it has corners.
void check_contract(med_model* m) {
    const auto ids = array<int32_t>(m, MED_FACE_IDS), offsets = array<int32_t>(m, MED_LOOP_OFFSETS),
               loops = array<int32_t>(m, MED_LOOP_VERTICES);
    const auto vertices = static_cast<int32_t>(array<float>(m, MED_POSITIONS).size() / 3);
    CHECK(std::set<int32_t>(ids.begin(), ids.end()).size() == ids.size());
    std::map<int32_t, int32_t> triangles;
    for (size_t f = 0; f < ids.size(); ++f) {
        const std::set<int32_t> loop(loops.begin() + offsets[f], loops.begin() + offsets[f + 1]);
        CHECK(static_cast<int32_t>(loop.size()) == offsets[f + 1] - offsets[f] && loop.size() >= 3);
        CHECK(*loop.begin() >= 0 && *loop.rbegin() < vertices);
        CHECK(ids[f] >= 0 && ids[f] < med_face_id_bound(m));
        triangles[ids[f]] = static_cast<int32_t>(loop.size()) - 2;
    }
    const Mesh mesh(med_derived(m));
    if (mesh == nullptr) return;
    for (int32_t face : array<int32_t>(mesh.get(), CO_MESH_A_TRI_FACE_IDS)) --triangles[face];
    CHECK(std::all_of(triangles.begin(), triangles.end(), [](const auto& t) { return t.second == 0; }));
}

struct Line {
    std::istringstream in;
    explicit Line(const std::string& s) : in(s) {}
    int32_t i() {
        int32_t v = 0;
        in >> v;
        return v;
    }
    float f() {
        std::string s;
        in >> s;
        return std::bit_cast<float>(static_cast<uint32_t>(std::stoul(s, nullptr, 16)));
    }
    std::vector<int32_t> is(int n) {
        std::vector<int32_t> v;
        while (n-- > 0) v.push_back(i());
        return v;
    }
    std::vector<float> fs(int n) {
        std::vector<float> v;
        while (n-- > 0) v.push_back(f());
        return v;
    }
};

// The primitives as they were when the edits were recorded. `shape`: its number and size, as in the files.
med_geometry recorded_shape(const std::string& shape) {
    static std::vector<float> positions, uvs;
    static std::vector<int32_t> indices, faces;
    std::ifstream file(MASON_MODEL_EDITS "java_shapes.txt");
    std::string line;
    while (std::getline(file, line) && !line.starts_with(shape)) {}
    CHECK(file.good());
    Line a(line.substr(line.find('=') + 1));
    const int32_t vertices = a.i();
    positions = a.fs(vertices * 3);
    uvs = a.fs(vertices * 2);
    const int32_t triangles = a.i();
    indices = a.is(triangles * 3);
    faces = a.is(triangles);
    return {positions.data(), uvs.data(),    indices.data(), faces.data(),
            vertices,         triangles * 3, triangles,      *std::max_element(faces.begin(), faces.end()) + 1};
}

void replay(med_model* m, Snapshot& snapshot, const std::string& edit, Line& a) {
    med_change change{};
    if (edit == "part") {
        std::string id;
        a.in >> id;
        std::string shape, word;
        for (int n = 0; n < 4 && a.in >> word; ++n) shape += word + ' ';
        const auto origin = a.fs(3);
        const med_part p = part(id.c_str(), "part", {origin[0], origin[1], origin[2]});
        const med_geometry g = recorded_shape(shape);
        CHECK(med_part_add(m, &p, &g, nullptr) >= 0);
    } else if (edit == "remove") {
        CHECK(med_part_remove(m, a.i(), &change) == MED_OK);
    } else if (edit == "place") {
        const int32_t p = a.i();
        CHECK(med_parts_transform(m, &p, a.fs(12).data(), 1, &change) >= 0);
    } else if (edit == "attach") {
        const int32_t p = a.i();
        med_part parent{};
        CHECK(med_part_at(m, a.i(), &parent) == MED_OK);
        const std::string id = parent.id;
        med_part_attach(m, p, id.c_str(), &change);
    } else if (edit == "show") {
        const int32_t p = a.i();
        med_part_show(m, p, a.i(), &change);
    } else if (edit == "vertex") {
        const int32_t p = a.i(), v = a.i();
        med_part_move_vertex(m, p, v, a.fs(3).data(), &change);
    } else if (edit == "hold") {
        med_parts_hold(m);
    } else if (edit == "release") {
        med_parts_release(m, &change);
    } else if (edit == "move") {
        const int32_t n = a.i();
        const auto ids = a.is(n);
        CHECK(med_move_vertices(m, ids.data(), a.fs(3 * n).data(), n, &change) == MED_OK);
    } else if (edit == "commit") {
        CHECK(med_commit(m, &change) == MED_OK);
    } else if (edit == "subdivide") {
        const auto e = a.is(2);
        med_subdivide_edge(m, e[0], e[1], a.f(), &change);
    } else if (edit == "split") {
        const auto e = a.is(2);
        med_split_faces(m, e[0], e[1], &change);
    } else if (edit == "delete") {
        med_delete_face(m, a.i(), &change);
    } else if (edit == "create") {
        med_create_face(m, a.is(4).data(), 4, 0, &change);
    } else if (edit == "merge") {
        const auto v = a.is(3);
        med_merge_vertices(m, v[0], v.data() + 1, 2, &change);
    } else if (edit == "scale") {
        const auto f = a.is(2);
        med_scale_faces(m, f.data(), 2, a.f(), nullptr, &change);
    } else if (edit == "inset") {
        const auto f = a.is(2);
        med_inset_faces(m, f.data(), 2, a.f(), &change);
    } else if (edit == "extrude") {
        const auto f = a.is(2);
        med_extrude_faces(m, f.data(), 2, a.f(), &change);
    } else if (edit == "map") {
        const auto v = a.is(4);
        const auto r = a.fs(4);
        const med_material material{v[1], 0, 0, 0, 0xffffffffu, 0, {}, "M"};
        const co_face_mapping map{v[0], v[1], r[0], r[1], r[2], r[3], v[2], 1};
        CHECK(med_set_material(m, &material) == MED_OK && med_map_faces(m, &map, &v[3], 1) == MED_OK);
        CHECK(med_derive(m, &change) == MED_OK);
    } else if (edit == "capture") {
        snapshot.reset(med_capture(m));
    } else if (edit == "restore") {
        CHECK(med_restore(m, snapshot.get(), nullptr, &change) == MED_OK);
        CHECK(med_same_snapshot(snapshot.get(), Snapshot(med_capture(m)).get()) == 1);
    } else if (edit == "take") {
        const auto c = a.is(2);
        CHECK(med_parts_take_corners(m, c.data(), a.fs(6).data(), 2) == MED_OK);
    } else {
        std::fprintf(stderr, "unknown edit %s\n", edit.c_str());
        ++failures;
    }
}

void recorded_edits() {
    std::ifstream file(MASON_MODEL_EDITS "java_edits.txt");
    CHECK(file.good());
    Model m;
    Snapshot snapshot;
    int number = 0, edits = 0;
    for (std::string line; std::getline(file, line);) {
        ++number;
        if (line.empty() || line[0] == '#') continue;
        if (line == "model") {
            m = model(MED_EDITS_STAY);  // as it was when they were recorded
            snapshot.reset();
            continue;
        }
        const size_t eq = line.find(" = ");
        Line a(line.substr(0, eq));
        std::string edit;
        a.in >> edit;
        replay(m.get(), snapshot, edit, a);
        const uint64_t expected = std::stoull(line.substr(eq + 3), nullptr, 16);
        if (digest(m.get()) != expected) {
            std::fprintf(stderr, "java_edits.txt:%d differs: %s\n", number, line.c_str());
            ++failures;
            return;
        }
        check_contract(m.get());
        ++edits;
    }
    CHECK(edits > 400);
}

// ---- The rest ---------------------------------------------------------------------------------------------------------------------

// A w x h sheet of unit quads in z = 0; face id = row * w + column.
Model sheet(int32_t w, int32_t h) {
    Model m = model();
    std::vector<float> p;
    for (int32_t y = 0; y <= h; ++y) {
        for (int32_t x = 0; x <= w; ++x) p.insert(p.end(), {static_cast<float>(x), static_cast<float>(y), 0});
    }
    CHECK(med_add_vertices(m.get(), p.data(), (w + 1) * (h + 1)) == 0);
    for (int32_t y = 0; y < h; ++y) {
        for (int32_t x = 0; x < w; ++x) {
            const int32_t v = y * (w + 1) + x;
            const int32_t loop[4] = {v, v + 1, v + w + 2, v + w + 1};
            CHECK(med_add_face(m.get(), -1, loop, 4, nullptr) == y * w + x);
        }
    }
    CHECK(med_derive(m.get(), nullptr) == MED_OK);
    return m;
}

void refusals() {
    Model m = sheet(1, 1);
    const int32_t twice[3] = {0, 1, 0}, missing[3] = {0, 1, 9}, good[3] = {0, 1, 2};
    CHECK(med_add_face(m.get(), -1, twice, 3, nullptr) == MED_ERR_ARG);
    CHECK(std::string(med_last_error()).find("repeats vertex id 0") != std::string::npos);
    CHECK(med_add_face(m.get(), -1, missing, 3, nullptr) == MED_ERR_ARG);
    CHECK(med_add_face(m.get(), -1, good, 2, nullptr) == MED_ERR_ARG);
    CHECK(med_add_face(m.get(), 0, good, 3, nullptr) == MED_ERR_ARG);
    CHECK(med_add_face(m.get(), 1 << 26, good, 3, nullptr) == MED_ERR_RANGE);
    CHECK(med_set_loop(m.get(), 7, good, 3, nullptr) == MED_ERR_RANGE);
    CHECK(med_create_face(m.get(), twice, 3, 0, nullptr) == MED_NONE && med_last_error()[0] == 0);
    CHECK(med_subdivide_edge(m.get(), 0, 3, 0.5f, nullptr) == MED_NONE);
    CHECK(med_delete_face(m.get(), 5, nullptr) == MED_NONE);
    CHECK(med_part_remove(m.get(), 0, nullptr) == MED_ERR_RANGE);
    CHECK(med_derive(nullptr, nullptr) == MED_ERR_ARG);
    co_face_mapping crooked{0, 0, 0, 0, 1, 1, 45, 1};
    CHECK(med_map_faces(m.get(), &crooked, nullptr, 1) == MED_ERR_ARG);
    // Nothing of it stuck
    CHECK(array<int32_t>(m.get(), MED_FACE_IDS) == std::vector<int32_t>{0});

    const float xyz[9] = {0, 0, 0, 1, 0, 0, 0, 1, 0};
    const int32_t outside[3] = {0, 1, 3}, inside[3] = {0, 1, 2}, face[2] = {0, 0};
    med_geometry g{xyz, nullptr, outside, nullptr, 3, 3, 0, 1};
    const med_part p = part("a", "A");
    CHECK(med_part_add(m.get(), &p, &g, nullptr) == MED_ERR_ARG);
    CHECK(std::string(med_last_error()).find("index 3 at position 2") != std::string::npos);
    g.indices = inside;
    g.triangle_faces = face;
    g.triangle_count = 2;
    CHECK(med_part_add(m.get(), &p, &g, nullptr) == MED_ERR_ARG);
    g.triangle_count = 1;
    CHECK(med_part_add(m.get(), &p, &g, nullptr) == 0);
    CHECK(med_part_add(m.get(), &p, &g, nullptr) == MED_ERR_ARG);  // the id is taken
    CHECK(med_part_count(m.get()) == 1);
}

// Without a change only the mesh is edited; a deleted face's id never comes back.
void bare_operations() {
    Model m = sheet(2, 1);
    const Mesh before(med_derived(m.get()));
    CHECK(med_delete_face(m.get(), 1, nullptr) == MED_OK);
    CHECK(med_is_live(m.get()) == 0);
    CHECK(Mesh(med_derived(m.get())).get() == before.get());
    const int32_t faces[1] = {0};
    CHECK(med_extrude_faces(m.get(), faces, 1, 1.0f, nullptr) == 1);
    const auto r = results(m.get());
    CHECK(r.size() == 10 && r[0] == 0 && r[1] == 4 && r[2] == 2 && r[5] == 5 && r[6] == 6);
    CHECK(med_mappings(m.get(), nullptr, nullptr, 0) == 0);
    med_change change{};
    CHECK(med_derive(m.get(), &change) == MED_OK);
    CHECK((change.flags & (MED_DERIVED | MED_STRUCTURE | MED_TRIANGLES)) == (MED_DERIVED | MED_STRUCTURE | MED_TRIANGLES));
    CHECK(change.derivations == 1 && med_is_live(m.get()) == 1);
    // The mesh handed out before is still what it was
    CHECK(array<int32_t>(before.get(), CO_MESH_A_FACE_IDS).size() == 2);
    check_contract(m.get());
}

void moves_and_deferral() {
    Model m = sheet(40, 40);
    med_change c{};
    const int32_t ends[2] = {0, 1680}, one[1] = {5};  // opposite corners: two spans
    const float to[6] = {0, 0, 1, 40, 40, 2};
    CHECK(med_move_vertices(m.get(), ends, to, 2, &c) == MED_OK);
    CHECK((c.flags & MED_MOVED) != 0 && (c.flags & (MED_WHOLE | MED_DERIVED)) == 0 && c.span_count == 2);
    CHECK(c.spans[0] == 0 && c.spans[1] == 4 && c.spans[2] == 6396 && c.spans[3] == 4);
    CHECK(med_commit(m.get(), &c) == MED_OK && c.flags == MED_SETTLED);
    CHECK(med_commit(m.get(), &c) == MED_OK && c.flags == 0);

    med_defer_begin(m.get());
    med_defer_begin(m.get());
    CHECK(med_delete_face(m.get(), 3, &c) == MED_OK && (c.flags & MED_DERIVED) == 0);
    CHECK(med_move_vertices(m.get(), one, to, 1, &c) == MED_OK && c.flags == MED_STALE);
    CHECK(med_defer_end(m.get(), &c) == MED_OK && c.flags == 0);
    CHECK(med_defer_end(m.get(), &c) == MED_OK && c.derivations == 1);
    CHECK(med_commit(m.get(), &c) == MED_OK && c.flags == 0);  // the derivation held the move
    const Mesh a(med_derived(m.get())), b(med_derive_with(m.get(), nullptr, CO_MESH_STAGE_ALL));
    CHECK(array<float>(a.get(), CO_MESH_A_CORNER_POSITIONS) == array<float>(b.get(), CO_MESH_A_CORNER_POSITIONS));
}

using Walk = int32_t (*)(const co_mesh*, int32_t, int32_t*, int32_t);
std::vector<int32_t> walk(Walk f, const co_mesh* mesh, int32_t from) {
    std::vector<int32_t> out(64);
    out.resize(static_cast<size_t>(f(mesh, from, out.data(), 64)));
    return out;
}

void walks() {
    Model flat = sheet(3, 2);  // vertices 0..3 / 4..7 / 8..11, faces 0 1 2 / 3 4 5
    const Mesh mesh(med_derived(flat.get()));
    auto edge = [&](int32_t a, int32_t b) { return co_mesh_find_edge(mesh.get(), a, b); };
    // Across the faces, and beside them
    CHECK(walk(med_edge_loop, mesh.get(), edge(1, 5)) == (std::vector<int32_t>{edge(0, 4), edge(1, 5), edge(2, 6), edge(3, 7)}) ||
          walk(med_edge_loop, mesh.get(), edge(1, 5)) == (std::vector<int32_t>{edge(3, 7), edge(2, 6), edge(1, 5), edge(0, 4)}));
    CHECK(walk(med_edge_loop, mesh.get(), 999).empty());
    int32_t out[8];
    CHECK(med_face_loop(mesh.get(), 1, edge(1, 5), out, 8) == 3 && out[0] + out[2] == 2 && out[1] == 1);
    CHECK(med_face_loop(mesh.get(), 1, edge(0, 1), out, 8) == 0);  // not an edge of that face
    CHECK(med_face_loop(mesh.get(), 1, edge(1, 5), out, 1) == 3);  // more than fits
    const auto inner = walk(med_vertex_ring, mesh.get(), 5), corner = walk(med_vertex_ring, mesh.get(), 0);
    CHECK(std::set<int32_t>(inner.begin(), inner.end()) == (std::set<int32_t>{1, 4, 6, 9}) && inner.size() == 4);
    CHECK(corner == (std::vector<int32_t>{1, 4}));
    CHECK(walk(med_border_chain, mesh.get(), 0).size() == 10 && walk(med_border_chain, mesh.get(), 5).empty());
    CHECK(med_face_bend(mesh.get(), 0) == 0.0f && med_face_bend(mesh.get(), 99) < 0);

    Model cube = model();
    add_shape(cube.get(), "a", MED_CUBE);
    add_shape(cube.get(), "b", MED_CUBE, {1, 1, 1});
    const int32_t b = 1;
    const float away[12] = {0, 0, 0, 5, 0, 0, 0, 0, 0, 1, 1, 1};
    CHECK(med_parts_transform(cube.get(), &b, away, 1, nullptr) == 1);
    const Mesh two(med_derived(cube.get()));
    std::vector<int32_t> island(12);
    CHECK(med_face_islands(two.get(), island.data(), 12) == 2);
    CHECK(island == (std::vector<int32_t>{0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1}));
    const auto round = walk(med_edge_loop, two.get(), 0);  // closed: from its start, once round
    CHECK(round.size() == 4 && round[0] == 0 && std::set<int32_t>(round.begin(), round.end()).size() == 4);
    CHECK(med_edge_loop(nullptr, 0, out, 8) == 0);
}

void winding() {
    med_winding w{};
    Model m = model();
    add_shape(m.get(), "a", MED_CUBE);
    CHECK(med_analyze_winding(m.get(), &w) == MED_OK && w.closed == 1 && w.reason == MED_SOLID && w.face_count == 6);
    CHECK(std::fabs(w.volume - 1.0f) < 1e-5f);
    for (int32_t f = 0; f < 6; ++f) CHECK(w.faces[f].orientation == MED_OUTWARD && w.faces[f].method == MED_BY_PARITY);
    // One face turned over
    auto loops = array<int32_t>(m.get(), MED_LOOP_VERTICES);
    const std::vector<int32_t> turned(loops.rend() - 4, loops.rend());
    CHECK(med_set_loop(m.get(), 0, turned.data(), 4, nullptr) == MED_OK);
    CHECK(med_analyze_winding(m.get(), &w) == MED_OK && w.faces[0].orientation == MED_INWARD && w.faces[1].orientation == MED_OUTWARD);
    // Without one it is open: only the box can tell
    CHECK(med_delete_face(m.get(), 0, nullptr) == MED_OK);
    CHECK(med_analyze_winding(m.get(), &w) == MED_OK && w.closed == 0 && w.reason == MED_OPEN && w.face_count == 5);
    CHECK(w.faces[0].orientation == MED_OUTWARD && w.faces[0].method == MED_BY_BOX);
    CHECK(med_analyze_winding(model().get(), &w) == MED_OK && w.reason == MED_NO_FACES);
}

// Is the texture of every triangle the right way round for who sees it wound counter-clockwise? Its u runs right and its v down.
bool reads_from_outside(const med_geometry& g) {
    for (int32_t t = 0; t < g.triangle_count; ++t) {
        double e[2][3], uv[2][2];
        for (int k = 0; k < 2; ++k) {
            const int32_t from = g.indices[t * 3], to = g.indices[t * 3 + k + 1];
            for (int c = 0; c < 3; ++c) e[k][c] = double{g.positions[to * 3 + c]} - double{g.positions[from * 3 + c]};
            for (int c = 0; c < 2; ++c) uv[k][c] = double{g.uvs[to * 2 + c]} - double{g.uvs[from * 2 + c]};
        }
        const double area = std::hypot(e[0][1] * e[1][2] - e[0][2] * e[1][1], e[0][2] * e[1][0] - e[0][0] * e[1][2],
                                       e[0][0] * e[1][1] - e[0][1] * e[1][0]);
        if (area > 1e-6 && uv[0][0] * uv[1][1] - uv[0][1] * uv[1][0] >= 0) return false;  // (a pole's quad has an empty half)
    }
    return true;
}

// Each shape is made of whole faces that look outward.
void shapes() {
    const float size[3] = {2, 0.5f, 3};
    const std::set<int32_t> flat{MED_PANE, MED_SPRITE, MED_CROSS};  // no inside (ShapeFrontFaceTest has their fronts)
    for (int32_t s = 0; s < MED_SHAPE_COUNT; ++s) {
        med_geometry g{};
        CHECK(med_shape(s, size, &g) == MED_OK && g.triangle_count * 3 == g.index_count);
        CHECK(*std::max_element(g.triangle_faces, g.triangle_faces + g.triangle_count) + 1 == g.face_count);
        Model m = model();
        CHECK(reads_from_outside(g));
        CHECK(add_shape(m.get(), "s", s, {size[0], size[1], size[2]}) == 0);
        check_contract(m.get());
        if (flat.contains(s)) continue;
        med_winding w{};
        CHECK(med_analyze_winding(m.get(), &w) == MED_OK && w.closed == 1 && w.reason == MED_SOLID && w.volume > 0);
        CHECK(std::all_of(w.faces, w.faces + w.face_count, [](const auto& f) { return f.orientation == MED_OUTWARD; }));
    }
    med_geometry g{};
    CHECK(med_shape(MED_SHAPE_COUNT, size, &g) == MED_ERR_RANGE);
}

// Vertices dropped onto others go to the nearest one within a millimetre, as looking at all of them would find.
void merge_by_place() {
    std::mt19937 rng(6);
    std::uniform_real_distribution<float> close(-0.0012f, 0.0012f);
    for (int round = 0; round < 30; ++round) {
        Model m = sheet(6, 6);
        const auto p = array<float>(m.get(), MED_POSITIONS);
        std::vector<int32_t> dropped{8, 10, 12, 24};
        std::vector<float> to;
        for (int32_t v : dropped) {
            const int32_t onto = v + 7 + (round % 2);
            for (int k = 0; k < 3; ++k) to.push_back(p[static_cast<size_t>(onto) * 3 + static_cast<size_t>(k)] + close(rng));
        }
        CHECK(med_move_vertices(m.get(), dropped.data(), to.data(), 4, nullptr) == MED_OK);
        const auto now = array<float>(m.get(), MED_POSITIONS);
        std::map<int32_t, int32_t> expected;
        for (int32_t v : dropped) {
            float best = 1e-3f * 1e-3f;
            for (int32_t o = 0; o < static_cast<int32_t>(now.size() / 3); ++o) {
                if (std::find(dropped.begin(), dropped.end(), o) != dropped.end()) continue;
                float d = 0;
                for (size_t k = 0; k < 3; ++k) {
                    const float x = now[static_cast<size_t>(o) * 3 + k] - now[static_cast<size_t>(v) * 3 + k];
                    d += x * x;
                }
                if (d <= best) {
                    best = d;
                    expected[v] = o;
                }
            }
        }
        med_change c{};
        CHECK(med_merge_coincident(m.get(), dropped.data(), 4, &c) == static_cast<int32_t>(expected.size()));
        CHECK(c.derivations == (expected.empty() ? 0 : 1));
        const auto loops = array<int32_t>(m.get(), MED_LOOP_VERTICES);
        for (int32_t v : dropped) {
            const bool used = std::find(loops.begin(), loops.end(), v) != loops.end();
            CHECK(used == !expected.contains(v));
        }
        check_contract(m.get());
    }
}

int32_t bone(void* user, const char* id, float out[16]) {
    if (std::strcmp(id, "bone") != 0) return -1;
    // It may look at the parts while it is asked
    med_part p{};
    CHECK(med_part_at(static_cast<med_model*>(user), 0, &p) == MED_OK);
    std::fill_n(out, 16, 0.0f);
    out[0] = out[5] = out[10] = out[15] = 1;
    out[13] = 10;  // ten up
    return 2;      // affine
}

void parts_and_palette() {
    Model m = model();
    add_shape(m.get(), "a", MED_CUBE);
    add_shape(m.get(), "b", MED_CUBE);
    med_set_parents(m.get(), bone, m.get());
    CHECK(med_part_attach(m.get(), 0, "bone", nullptr) == MED_OK);
    CHECK(med_part_attach(m.get(), 0, "bone", nullptr) == MED_NONE);
    CHECK(med_part_attach(m.get(), 1, "a", nullptr) == MED_OK && med_part_attach(m.get(), 0, "b", nullptr) == MED_NONE);
    float box[6];
    CHECK(med_bounds(m.get(), box) == MED_OK && box[1] == 9.5f && box[4] == 10.5f);

    // A held part moves on the palette, and the bake after it puts its vertices there
    med_binding bound{};
    CHECK(med_palette_bind(m.get(), nullptr, 0, &bound) == MED_OK && bound.slot_count == 3 && bound.corner_count == 48);
    const float identity[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    std::vector<float> slots(48);
    CHECK(med_palette_fill(m.get(), identity, 30, nullptr, slots.data(), 3) == 0);
    CHECK(med_palette_fill(m.get(), identity, 30, nullptr, slots.data(), 2) == MED_ERR_ARG);
    med_change c{};
    const int32_t b = 1;
    const float up[12] = {0, 0, 0, 0, 2, 0, 0, 0, 0, 1, 1, 1};
    med_parts_hold(m.get());
    CHECK(med_parts_transform(m.get(), &b, up, 1, &c) == 1 && c.flags == 0);
    CHECK(med_palette_fill(m.get(), identity, 30, nullptr, slots.data(), 3) == 1);
    CHECK(slots[16 + 13] == 0 && slots[32 + 13] == 2);
    int32_t holds = 0, pending = 0;
    int64_t bakes = 0;
    med_parts_state(m.get(), &holds, &pending, &bakes);
    CHECK(holds == 1 && pending == 1);
    CHECK(med_parts_release(m.get(), &c) == 1 && (c.flags & (MED_BAKED | MED_DERIVED)) == (MED_BAKED | MED_DERIVED));
    CHECK(med_bounds(m.get(), box) == MED_OK && box[4] == 12.5f);
    CHECK(med_parts_bake_if_moved(m.get(), &c) == 0);

    // A pose needs no bake
    CHECK(med_parents_moved(m.get(), MED_POSED, &c) == MED_OK && c.flags == 0);

    // Removing a part moves the others' faces, and their textures with them
    const int32_t faces[2] = {1, 7}, materials[2] = {3, 3};
    CHECK(med_map_whole(m.get(), faces, materials, 2) == 2);  // no such material
    CHECK(med_part_remove(m.get(), 0, &c) == MED_OK && (c.flags & MED_TEXTURES) != 0);
    co_face_mapping map{};
    CHECK(med_mappings(m.get(), &map, nullptr, 1) == 1 && map.face_id == 1);
    med_part left{};
    CHECK(med_part_at(m.get(), 0, &left) == MED_OK && std::string(left.id) == "b" && std::string(left.parent) == "bone");

    Model alone = model(MED_PARTS_ONLY);
    add_shape(alone.get(), "a", MED_CUBE);
    med_geometry g{};
    CHECK(med_baked(alone.get(), &g) == 0 && g.vertex_count == 24 && Mesh(med_derived(alone.get())) == nullptr);
}

void uv_packing() {
    Model m = sheet(4, 1);
    const int32_t faces[4] = {0, 1, 2, 3}, material[4] = {0, 0, 0, 0};
    CHECK(med_map_whole(m.get(), faces, material, 4) == 0);
    float stats[2];
    CHECK(med_pack_uvs(m.get(), stats) == 4 && stats[0] == 2 && stats[1] == 1.0f);
    std::array<co_face_mapping, 4> r{};
    CHECK(med_mappings(m.get(), r.data(), nullptr, 4) == 4);
    for (size_t i = 0; i < 4; ++i) {
        CHECK(r[i].u0 >= 0 && r[i].v0 >= 0 && r[i].u1 <= 1 && r[i].v1 <= 1 && r[i].u1 - r[i].u0 == 0.5f);
        for (size_t j = 0; j < i; ++j) CHECK(r[i].u1 <= r[j].u0 || r[j].u1 <= r[i].u0 || r[i].v1 <= r[j].v0 || r[j].v1 <= r[i].v0);
    }
}

}  // namespace

int main() {
    CHECK(med_abi_version() == MED_ABI_VERSION);
    recorded_edits();
    refusals();
    bare_operations();
    moves_and_deferral();
    walks();
    winding();
    shapes();
    merge_by_place();
    parts_and_palette();
    uv_packing();
    if (failures == 0) std::printf("model_edit: ok\n");
    return failures == 0 ? 0 : 1;
}
