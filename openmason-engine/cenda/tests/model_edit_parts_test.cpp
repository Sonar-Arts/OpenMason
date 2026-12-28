// model_edit_parts ctest: edits in the mesh must survive later changes of the parts.

#include "mason/model_edit.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace {

int failures = 0;
std::string current;

#define CHECK(cond)                                                                        \
    do {                                                                                   \
        if (!(cond)) {                                                                     \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s [%s]\n", __FILE__, __LINE__, #cond, \
                         current.c_str());                                                 \
            ++failures;                                                                    \
        }                                                                                  \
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
    if (n <= 0 || p == nullptr) return {};
    const T* first = static_cast<const T*>(p);
    return std::vector<T>(first, first + n);
}

template <typename T>
std::vector<T> array(const co_mesh* m, int32_t which) {
    const void* p = nullptr;
    const int64_t n = m != nullptr ? co_mesh_array(m, which, &p) : 0;
    if (n <= 0 || p == nullptr) return {};
    const T* first = static_cast<const T*>(p);
    return std::vector<T>(first, first + n);
}

std::vector<int32_t> results(med_model* m) {
    const int32_t* p = nullptr;
    const int64_t n = med_results(m, &p);
    if (n <= 0 || p == nullptr) return {};
    return std::vector<int32_t>(p, p + n);
}

med_part part(const char* id, std::array<float, 3> position = {0, 0, 0},
              std::array<float, 3> rotation = {0, 0, 0}, std::array<float, 3> scale = {1, 1, 1}) {
    med_part p{};
    p.id = id;
    p.name = "part";
    std::copy(position.begin(), position.end(), p.position);
    std::copy(rotation.begin(), rotation.end(), p.rotation);
    std::copy(scale.begin(), scale.end(), p.scale);
    p.visible = 1;
    return p;
}

int32_t add_shape(med_model* m, const char* id, int32_t shape, std::array<float, 3> size = {1, 1, 1},
                  std::array<float, 3> position = {0, 0, 0}, std::array<float, 3> rotation = {0, 0, 0},
                  std::array<float, 3> scale = {1, 1, 1}) {
    med_geometry g{};
    const int32_t shaped = med_shape(shape, size.data(), &g);
    CHECK(shaped == MED_OK);
    if (shaped != MED_OK) return -1;
    const med_part p = part(id, position, rotation, scale);
    med_change change{};
    const int32_t made = med_part_add(m, &p, &g, &change);
    CHECK(made >= 0);
    return made;
}

struct Setup {
    const char* name;
    int32_t count;
    int32_t edited;
    bool hidden_first;
    bool attached;
};

constexpr std::array<Setup, 5> kSetups{{
    {"one cube", 1, 0, false, false},
    {"two cubes", 2, 0, false, false},
    {"three cubes, edit middle", 3, 1, false, false},
    {"two cubes, first hidden", 2, 1, true, false},
    {"parent and child", 2, 1, false, true},
}};

enum class OpKind { Extrude, Inset, Delete, DeleteCreate, Subdivide, Split, Merge, Scale, ExtrudeInset };

struct Operation {
    const char* name;
    OpKind kind;
};

constexpr std::array<Operation, 9> kOperations{{
    {"extrude", OpKind::Extrude},
    {"inset", OpKind::Inset},
    {"delete", OpKind::Delete},
    {"delete and create", OpKind::DeleteCreate},
    {"subdivide edge", OpKind::Subdivide},
    {"split quad", OpKind::Split},
    {"merge neighbours", OpKind::Merge},
    {"scale two faces", OpKind::Scale},
    {"extrude then inset", OpKind::ExtrudeInset},
}};

Model make_setup(const Setup& s) {
    Model m = model();
    med_change change{};
    for (int32_t i = 0; i < s.count; ++i) {
        std::array<float, 3> position{3.0f * static_cast<float>(i), 0, 0};
        std::array<float, 3> rotation{0, 0, 0};
        std::array<float, 3> scale{1, 1, 1};
        std::string id = "p" + std::to_string(i);
        if (s.attached && i == 0) {
            id = "parent";
            position = {2, 3, 4};
            rotation = {15, 25, 35};
            scale = {2, 2, 2};
        }
        if (s.attached && i == 1) {
            id = "child";
            position = {0, 2, 0};
        }
        add_shape(m.get(), id.c_str(), MED_CUBE, {1, 1, 1}, position, rotation, scale);
    }
    if (s.hidden_first) CHECK(med_part_show(m.get(), 0, 0, &change) == MED_OK);
    if (s.attached) CHECK(med_part_attach(m.get(), 1, "parent", &change) == MED_OK);
    return m;
}

using Transform = std::array<float, 12>;

Transform transform_of(const med_part& p) {
    Transform t{};
    std::copy_n(p.origin, 3, t.begin());
    std::copy_n(p.position, 3, t.begin() + 3);
    std::copy_n(p.rotation, 3, t.begin() + 6);
    std::copy_n(p.scale, 3, t.begin() + 9);
    return t;
}

std::vector<int32_t> faces_of(med_model* m, const med_part& p) {
    const auto ids = array<int32_t>(m, MED_FACE_IDS);
    std::vector<int32_t> out;
    for (int32_t id : ids) {
        if (id >= p.face_start && id < p.face_start + p.face_count) out.push_back(id);
    }
    return out;
}

std::map<int32_t, std::vector<int32_t>> face_loops(med_model* m) {
    const auto ids = array<int32_t>(m, MED_FACE_IDS);
    const auto offsets = array<int32_t>(m, MED_LOOP_OFFSETS);
    const auto vertices = array<int32_t>(m, MED_LOOP_VERTICES);
    std::map<int32_t, std::vector<int32_t>> out;
    if (offsets.size() != ids.size() + 1) {
        CHECK(false);
        return out;
    }
    for (size_t f = 0; f < ids.size(); ++f) {
        const int32_t first = offsets[f], last = offsets[f + 1];
        if (first < 0 || last < first || static_cast<size_t>(last) > vertices.size()) {
            CHECK(false);
            continue;
        }
        out.emplace(ids[f], std::vector<int32_t>(vertices.begin() + first, vertices.begin() + last));
    }
    return out;
}

struct Target {
    int32_t face = -1;
    int32_t second = -1;
    std::vector<int32_t> loop;
    bool valid = false;
};

Target target_for(med_model* m, int32_t part_index, OpKind kind) {
    med_part p{};
    if (med_part_at(m, part_index, &p) != MED_OK) {
        CHECK(false);
        return {};
    }
    const std::vector<int32_t> faces = faces_of(m, p);
    if (faces.empty() || (kind == OpKind::Scale && faces.size() < 2)) {
        CHECK(false);
        return {};
    }
    Target out;
    out.face = faces.front();
    if (kind == OpKind::Scale) out.second = faces[1];
    const auto loops = face_loops(m);
    const auto found = loops.find(out.face);
    if (found == loops.end() || found->second.size() < 2 || (kind == OpKind::Split && found->second.size() != 4)) {
        CHECK(false);
        return {};
    }
    out.loop = found->second;
    out.valid = true;
    return out;
}

bool apply_operation(med_model* m, const Operation& op, int32_t edited_part) {
    Target t = target_for(m, edited_part, op.kind);
    if (!t.valid) return false;
    med_change change{};
    switch (op.kind) {
        case OpKind::Extrude: {
            const int32_t n = med_extrude_faces(m, &t.face, 1, 0.5f, &change);
            CHECK(n == 1);
            return n == 1;
        }
        case OpKind::Inset: {
            const int32_t n = med_inset_faces(m, &t.face, 1, 0.1f, &change);
            CHECK(n == 1);
            return n == 1;
        }
        case OpKind::Delete: {
            const int32_t n = med_delete_face(m, t.face, &change);
            CHECK(n == MED_OK);
            return n == MED_OK;
        }
        case OpKind::DeleteCreate: {
            const std::vector<int32_t> loop = t.loop;
            const int32_t deleted = med_delete_face(m, t.face, &change);
            CHECK(deleted == MED_OK);
            if (deleted != MED_OK) return false;
            const int32_t made = med_create_face(m, loop.data(), static_cast<int32_t>(loop.size()), 0, &change);
            CHECK(made >= 0);
            return made >= 0;
        }
        case OpKind::Subdivide: {
            const int32_t edge[2] = {t.loop[0], t.loop[1]};
            const int32_t made = med_subdivide_edge(m, edge[0], edge[1], 0.25f, &change);
            CHECK(made >= 0);
            return made >= 0;
        }
        case OpKind::Split: {
            const int32_t corners[2] = {t.loop[0], t.loop[2]};
            const int32_t n = med_split_faces(m, corners[0], corners[1], &change);
            CHECK(n == 1);
            return n == 1;
        }
        case OpKind::Merge: {
            const int32_t other = t.loop[1];
            const int32_t n = med_merge_vertices(m, t.loop[0], &other, 1, &change);
            CHECK(n == 1);
            return n == 1;
        }
        case OpKind::Scale: {
            const int32_t faces[2] = {t.face, t.second};
            const int32_t n = med_scale_faces(m, faces, 2, 1.5f, nullptr, &change);
            CHECK(n > 0);
            return n > 0;
        }
        case OpKind::ExtrudeInset: {
            const int32_t n = med_extrude_faces(m, &t.face, 1, 0.5f, &change);
            CHECK(n == 1);
            if (n != 1) return false;
            const std::vector<int32_t> r = results(m);
            if (r.size() < 2) {
                CHECK(false);
                return false;
            }
            int32_t face = r[0];
            const int32_t inset = med_inset_faces(m, &face, 1, 0.1f, &change);
            CHECK(inset == 1);
            return inset == 1;
        }
    }
    return false;
}

struct Corner {
    float x, y, z, u, v;
};
using Picture = std::map<int32_t, std::vector<Corner>>;

Picture picture(med_model* m) {
    Picture out;
    Mesh mesh(med_derived(m));
    if (mesh == nullptr) {
        CHECK(false);
        return out;
    }
    co_mesh_info info{};
    const int32_t info_result = co_mesh_info_get(mesh.get(), &info);
    CHECK(info_result == CO_OK);
    if (info_result != CO_OK || info.corner_count < 0 || info.face_count < 0) return out;
    const auto ids = array<int32_t>(mesh.get(), CO_MESH_A_FACE_IDS);
    const auto offsets = array<int32_t>(mesh.get(), CO_MESH_A_LOOP_OFFSETS);
    const auto loop_vertices = array<int32_t>(mesh.get(), CO_MESH_A_LOOP_VERTICES);
    const auto positions = array<float>(mesh.get(), CO_MESH_A_CORNER_POSITIONS);
    const auto uvs = array<float>(mesh.get(), CO_MESH_A_CORNER_UVS);
    const size_t corner_count = static_cast<size_t>(info.corner_count);
    const bool valid = ids.size() == static_cast<size_t>(info.face_count) && offsets.size() == ids.size() + 1 &&
                       loop_vertices.size() == corner_count && positions.size() == corner_count * 3 &&
                       uvs.size() == corner_count * 2;
    CHECK(valid);
    if (!valid) return out;
    for (size_t slot = 0; slot < ids.size(); ++slot) {
        const int32_t first = offsets[slot], last = offsets[slot + 1];
        if (first < 0 || last < first || static_cast<size_t>(last) > corner_count) {
            CHECK(false);
            return out;
        }
        std::vector<Corner> corners;
        for (int32_t c = first; c < last; ++c) {
            const size_t at = static_cast<size_t>(c);
            corners.push_back({positions[at * 3], positions[at * 3 + 1], positions[at * 3 + 2], uvs[at * 2],
                               uvs[at * 2 + 1]});
        }
        CHECK(!out.contains(ids[slot]));
        out[ids[slot]] = std::move(corners);
    }
    return out;
}

bool close_enough(float a, float b) { return std::fabs(a - b) <= 1e-5f; }

bool same_corner(const Corner& a, const Corner& b) {
    return close_enough(a.x, b.x) && close_enough(a.y, b.y) && close_enough(a.z, b.z) && close_enough(a.u, b.u) &&
           close_enough(a.v, b.v);
}

bool same_picture(const Picture& a, const Picture& b) {
    if (a.size() != b.size()) return false;
    auto ai = a.begin();
    auto bi = b.begin();
    for (; ai != a.end(); ++ai, ++bi) {
        if (ai->first != bi->first) return false;
        const auto& x = ai->second;
        const auto& y = bi->second;
        if (x.size() != y.size()) return false;
        if (x.empty()) continue;
        bool matched = false;
        for (size_t shift = 0; shift < x.size() && !matched; ++shift) {
            matched = true;
            for (size_t k = 0; k < x.size(); ++k) {
                if (!same_corner(x[k], y[(shift + k) % x.size()])) {
                    matched = false;
                    break;
                }
            }
        }
        if (!matched) return false;
    }
    return true;
}

Picture select_picture(const Picture& all, const std::vector<int32_t>& ids) {
    Picture out;
    for (int32_t id : ids) {
        const auto found = all.find(id);
        if (found != all.end()) out.emplace(found->first, found->second);
    }
    return out;
}

void check_picture(med_model* m, const Picture& expected) {
    const Picture actual = picture(m);
    const bool same = same_picture(expected, actual);
    if (!same) {
        std::fprintf(stderr, "picture mismatch: expected %zu faces, got %zu\n", expected.size(), actual.size());
    }
    CHECK(same);
}

struct GeometryCopy {
    std::vector<float> positions, uvs;
    std::vector<int32_t> indices, triangle_faces;
    int32_t vertex_count = 0, index_count = 0, triangle_count = 0, face_count = 0;
    bool has_uvs = false, has_faces = false;
};

GeometryCopy copy_geometry(med_model* m, int32_t part_index) {
    GeometryCopy out;
    med_geometry g{};
    const int32_t result = med_part_geometry(m, part_index, &g);
    CHECK(result == MED_OK);
    if (result != MED_OK) return out;
    out.vertex_count = g.vertex_count;
    out.index_count = g.index_count;
    out.triangle_count = g.triangle_count;
    out.face_count = g.face_count;
    out.has_uvs = g.uvs != nullptr;
    out.has_faces = g.triangle_faces != nullptr;
    if (g.positions == nullptr || g.indices == nullptr || g.vertex_count < 0 || g.index_count < 0 ||
        g.triangle_count < 0) {
        CHECK(false);
        return out;
    }
    out.positions.assign(g.positions, g.positions + static_cast<size_t>(g.vertex_count) * 3);
    out.indices.assign(g.indices, g.indices + g.index_count);
    if (out.has_uvs) out.uvs.assign(g.uvs, g.uvs + static_cast<size_t>(g.vertex_count) * 2);
    if (out.has_faces) out.triangle_faces.assign(g.triangle_faces, g.triangle_faces + g.triangle_count);
    return out;
}

bool same_float_bytes(const std::vector<float>& a, const std::vector<float>& b) {
    return a.size() == b.size() &&
           (a.empty() || std::memcmp(a.data(), b.data(), a.size() * sizeof(float)) == 0);
}

bool same_geometry(const GeometryCopy& a, const GeometryCopy& b) {
    return a.vertex_count == b.vertex_count && a.index_count == b.index_count && a.triangle_count == b.triangle_count &&
           a.face_count == b.face_count && a.has_uvs == b.has_uvs && a.has_faces == b.has_faces &&
           same_float_bytes(a.positions, b.positions) && same_float_bytes(a.uvs, b.uvs) && a.indices == b.indices &&
           a.triangle_faces == b.triangle_faces;
}

bool old_positions_stay(const GeometryCopy& before, const GeometryCopy& after) {
    if (after.positions.size() < before.positions.size()) return false;
    return before.positions.empty() ||
           std::memcmp(before.positions.data(), after.positions.data(), before.positions.size() * sizeof(float)) == 0;
}

void check_old_vertices(med_model* m, int32_t part_index, const GeometryCopy& before) {
    const GeometryCopy after = copy_geometry(m, part_index);
    CHECK(old_positions_stay(before, after));
    const med_grown* data = nullptr;
    const int32_t count = med_part_grown(m, part_index, &data);
    CHECK(count >= 0);
    if (count < 0) return;
    std::vector<med_grown> grown;
    if (count > 0) {
        if (data == nullptr) {
            CHECK(false);
            return;
        }
        grown.assign(data, data + count);
    }
    CHECK(count == after.vertex_count - before.vertex_count);
    if (count != after.vertex_count - before.vertex_count) return;
    for (int32_t i = 0; i < count; ++i) {
        const int32_t own = before.vertex_count + i;
        const med_grown& g = grown[static_cast<size_t>(i)];
        CHECK(g.a < own);
        CHECK(g.b < own);
    }
}

void check_ranges(med_model* m) {
    struct Info {
        int32_t index, vertex_start, vertex_count, face_start, face_count, geometry_vertices;
        bool visible;
    };
    std::vector<Info> infos;
    const int32_t count = med_part_count(m);
    for (int32_t i = 0; i < count; ++i) {
        med_part p{};
        med_geometry g{};
        const int32_t at = med_part_at(m, i, &p);
        const int32_t geometry = med_part_geometry(m, i, &g);
        CHECK(at == MED_OK && geometry == MED_OK);
        if (at != MED_OK || geometry != MED_OK) continue;
        infos.push_back({i, p.vertex_start, p.vertex_count, p.face_start, p.face_count, g.vertex_count, p.visible != 0});
    }
    const auto ids = array<int32_t>(m, MED_FACE_IDS);
    std::map<int32_t, int32_t> owner;
    for (const Info& p : infos) {
        if (!p.visible) continue;
        CHECK(p.vertex_count == p.geometry_vertices);
        for (int32_t id : ids) {
            if (id < p.face_start || id >= p.face_start + p.face_count) continue;
            CHECK(!owner.contains(id));
            owner[id] = p.index;
        }
    }
    for (int32_t id : ids) CHECK(owner.contains(id));
    for (const Info& p : infos) {
        if (!p.visible) continue;
        std::vector<size_t> places;
        for (size_t i = 0; i < ids.size(); ++i) {
            const auto found = owner.find(ids[i]);
            if (found != owner.end() && found->second == p.index) places.push_back(i);
        }
        if (!places.empty()) CHECK(places.back() - places.front() + 1 == places.size());
    }
    int32_t next_vertex = 0;
    for (const Info& p : infos) {
        if (!p.visible) continue;
        CHECK(p.vertex_start == next_vertex);
        next_vertex += p.geometry_vertices;
    }
}

void survives() {
    for (const Setup& s : kSetups) {
        for (const Operation& op : kOperations) {
            current = std::string(s.name) + "/" + op.name;
            Model m = make_setup(s);
            if (!apply_operation(m.get(), op, s.edited)) continue;
            const Picture expected = picture(m.get());
            med_change change{};
            CHECK(med_parts_bake(m.get(), &change) == MED_OK);
            check_picture(m.get(), expected);
            if (s.count > 1) {
                const int32_t other = s.edited == 0 ? 1 : 0;
                med_part p{};
                if (med_part_at(m.get(), other, &p) != MED_OK) {
                    CHECK(false);
                    continue;
                }
                const Transform original = transform_of(p);
                Transform away = original;
                away[3] += 4.0f;
                CHECK(med_parts_transform(m.get(), &other, away.data(), 1, &change) == 1);
                CHECK(med_parts_transform(m.get(), &other, original.data(), 1, &change) == 1);
                check_picture(m.get(), expected);
            }
            CHECK(med_part_show(m.get(), s.edited, 0, &change) == MED_OK);
            CHECK(med_part_show(m.get(), s.edited, 1, &change) == MED_OK);
            check_picture(m.get(), expected);
        }
    }
}

void ranges() {
    for (const Setup& s : kSetups) {
        if (s.count < 2) continue;
        for (const Operation& op : kOperations) {
            current = std::string(s.name) + "/" + op.name;
            Model m = make_setup(s);
            if (!apply_operation(m.get(), op, s.edited)) continue;
            check_ranges(m.get());
        }
    }
}

void results_are_final() {
    for (const Operation& op : kOperations) {
        if (op.kind != OpKind::Extrude && op.kind != OpKind::Inset && op.kind != OpKind::Split) continue;
        current = std::string("results_are_final/") + op.name;
        Model m = make_setup(kSetups[1]);
        if (!apply_operation(m.get(), op, 0)) continue;
        const auto ids = array<int32_t>(m.get(), MED_FACE_IDS);
        med_part first{};
        CHECK(med_part_at(m.get(), 0, &first) == MED_OK);
        const auto r = results(m.get());
        auto check_face = [&](int32_t id) {
            CHECK(std::find(ids.begin(), ids.end(), id) != ids.end());
            CHECK(id >= first.face_start && id < first.face_start + first.face_count);
        };
        if (op.kind == OpKind::Split) {
            CHECK(r.size() % 4 == 0);
            for (size_t i = 0; i + 3 < r.size(); i += 4) {
                check_face(r[i]);
                check_face(r[i + 1]);
            }
        } else {
            size_t at = 0;
            while (at < r.size()) {
                if (at + 2 > r.size()) {
                    CHECK(false);
                    break;
                }
                const int32_t n = r[at + 1];
                if (n < 0 || at + 2 + 2 * static_cast<size_t>(n) > r.size()) {
                    CHECK(false);
                    break;
                }
                check_face(r[at]);
                for (int32_t k = 0; k < n; ++k) check_face(r[at + 2 + static_cast<size_t>(k)]);
                at += 2 + 2 * static_cast<size_t>(n);
            }
            CHECK(at == r.size());
        }
    }

    current = "results_are_final/create_face";
    Model m = make_setup(kSetups[1]);
    const auto loops = face_loops(m.get());
    const auto found = loops.find(0);
    if (found == loops.end()) {
        CHECK(false);
        return;
    }
    const std::vector<int32_t> loop = found->second;
    med_change change{};
    const int32_t deleted = med_delete_face(m.get(), 0, &change);
    CHECK(deleted == MED_OK);
    if (deleted != MED_OK) return;
    const int32_t made = med_create_face(m.get(), loop.data(), static_cast<int32_t>(loop.size()), 0, &change);
    CHECK(made >= 0);
    const auto ids = array<int32_t>(m.get(), MED_FACE_IDS);
    CHECK(std::find(ids.begin(), ids.end(), made) != ids.end());
    med_part first{};
    CHECK(med_part_at(m.get(), 0, &first) == MED_OK);
    if (made >= 0) CHECK(made >= first.face_start && made < first.face_start + first.face_count);
    CHECK(results(m.get()).empty());
}

void old_vertices_stay() {
    for (const Setup& s : kSetups) {
        for (const Operation& op : kOperations) {
            if (op.kind == OpKind::Scale) continue;
            current = std::string(s.name) + "/" + op.name;
            Model m = make_setup(s);
            const GeometryCopy before = copy_geometry(m.get(), s.edited);
            if (!apply_operation(m.get(), op, s.edited)) continue;
            check_old_vertices(m.get(), s.edited, before);
        }
    }
}

std::vector<co_face_mapping> mappings(med_model* m) {
    const int32_t count = med_mappings(m, nullptr, nullptr, 0);
    CHECK(count >= 0);
    if (count <= 0) return {};
    std::vector<co_face_mapping> out(static_cast<size_t>(count));
    std::vector<int32_t> flags(static_cast<size_t>(count));
    CHECK(med_mappings(m, out.data(), flags.data(), count) == count);
    return out;
}

void textures_follow() {
    current = "textures_follow";
    Model m = make_setup(kSetups[1]);
    med_material material{};
    material.id = 5;
    material.tint = 0xffffffffu;
    material.name = "M";
    CHECK(med_set_material(m.get(), &material) == MED_OK);
    const co_face_mapping mapping{7, 5, 0.25f, 0.25f, 0.75f, 0.75f, 0, 1};
    CHECK(med_map_faces(m.get(), &mapping, nullptr, 1) == MED_OK);
    med_change change{};
    CHECK(med_derive(m.get(), &change) == MED_OK);
    const int32_t face = 2;
    CHECK(med_extrude_faces(m.get(), &face, 1, 0.5f, &change) == 1);
    const auto maps = mappings(m.get());
    int32_t found = 0;
    for (const co_face_mapping& map : maps) {
        if (map.material_id != 5) continue;
        ++found;
        CHECK(map.face_id == 11);
        CHECK(map.u0 == 0.25f && map.v0 == 0.25f && map.u1 == 0.75f && map.v1 == 0.75f);
        CHECK(map.face_id != 7);
    }
    CHECK(found == 1);
}

void undo() {
    for (const Operation& op : kOperations) {
        current = std::string("undo/") + op.name;
        Model m = make_setup(kSetups[1]);
        Snapshot before_snapshot(med_capture(m.get()));
        CHECK(before_snapshot != nullptr);
        const Picture before = picture(m.get());
        med_part first{};
        CHECK(med_part_at(m.get(), 0, &first) == MED_OK);
        const std::vector<int32_t> first_ids = faces_of(m.get(), first);
        const Picture before_first = select_picture(before, first_ids);
        if (!apply_operation(m.get(), op, 0)) continue;
        const Picture after = picture(m.get());
        Snapshot after_snapshot(med_capture(m.get()));
        CHECK(after_snapshot != nullptr);
        med_change change{};

        CHECK(med_restore(m.get(), before_snapshot.get(), nullptr, &change) == MED_OK);
        Snapshot same(med_capture(m.get()));
        CHECK(med_same_snapshot(before_snapshot.get(), same.get()) == 1);
        check_picture(m.get(), before);

        CHECK(med_restore(m.get(), after_snapshot.get(), nullptr, &change) == MED_OK);
        check_picture(m.get(), after);

        med_part second{};
        CHECK(med_part_at(m.get(), 1, &second) == MED_OK);
        Transform moved = transform_of(second);
        moved[3] += 4.0f;
        const int32_t part = 1;
        CHECK(med_parts_transform(m.get(), &part, moved.data(), 1, &change) == 1);
        CHECK(med_restore(m.get(), before_snapshot.get(), after_snapshot.get(), &change) == MED_OK);
        med_part now{};
        CHECK(med_part_at(m.get(), 1, &now) == MED_OK);
        CHECK(now.position[0] == moved[3] && now.position[1] == moved[4] && now.position[2] == moved[5]);
        const Picture restored = picture(m.get());
        CHECK(same_picture(before_first, select_picture(restored, first_ids)));
    }
}

void ids_do_not_come_back() {
    current = "ids_do_not_come_back";
    Model m = make_setup(kSetups[0]);
    med_change change{};
    CHECK(med_delete_face(m.get(), 5, &change) == MED_OK);
    CHECK(med_parts_bake(m.get(), &change) == MED_OK);
    const int32_t face = 0;
    CHECK(med_extrude_faces(m.get(), &face, 1, 0.5f, &change) == 1);
    const auto ids = array<int32_t>(m.get(), MED_FACE_IDS);
    CHECK(std::find(ids.begin(), ids.end(), 5) == ids.end());
}

void drag_case(bool return_home) {
    current = return_home ? "drag/return home" : "drag/move";
    Model m = make_setup(kSetups[1]);
    med_part second{};
    CHECK(med_part_at(m.get(), 1, &second) == MED_OK);
    const std::vector<int32_t> faces = faces_of(m.get(), second);
    if (faces.empty()) {
        CHECK(false);
        return;
    }
    const auto loops = face_loops(m.get());
    const auto found = loops.find(faces.front());
    if (found == loops.end()) {
        CHECK(false);
        return;
    }
    const std::vector<int32_t> vertices = found->second;
    const auto positions = array<float>(m.get(), MED_POSITIONS);
    std::vector<float> old_xyz;
    for (int32_t v : vertices) {
        if (v < 0 || static_cast<size_t>(v) * 3 + 2 >= positions.size()) {
            CHECK(false);
            return;
        }
        old_xyz.insert(old_xyz.end(), positions.begin() + v * 3, positions.begin() + v * 3 + 3);
    }
    GeometryCopy before;
    if (return_home) before = copy_geometry(m.get(), 1);
    std::vector<float> moved = old_xyz;
    for (size_t i = 1; i < moved.size(); i += 3) moved[i] += 0.5f;
    med_change change{};
    const int32_t count = static_cast<int32_t>(vertices.size());
    CHECK(med_move_vertices(m.get(), vertices.data(), moved.data(), count, &change) == MED_OK);
    CHECK(med_commit(m.get(), &change) == MED_OK);
    if (return_home) {
        CHECK(med_move_vertices(m.get(), vertices.data(), old_xyz.data(), count, &change) == MED_OK);
        CHECK(med_commit(m.get(), &change) == MED_OK);
    }
    CHECK(med_parts_take_vertices(m.get(), vertices.data(), count) == MED_OK);
    if (return_home) {
        const GeometryCopy after = copy_geometry(m.get(), 1);
        CHECK(same_geometry(before, after));
    } else {
        const Picture dragged = picture(m.get());
        CHECK(med_parts_bake(m.get(), &change) == MED_OK);
        check_picture(m.get(), dragged);
    }
}

void drag() {
    drag_case(false);
    drag_case(true);
}

}  // namespace

int main() {
    current = "main";
    CHECK(med_abi_version() == MED_ABI_VERSION);
    survives();
    ranges();
    results_are_final();
    old_vertices_stay();
    textures_follow();
    undo();
    ids_do_not_come_back();
    drag();
    if (failures == 0) std::printf("model_edit_parts: PASSED\n");
    return failures == 0 ? 0 : 1;
}
