#include "script/part_mesh.hpp"

#include "cenda/model.h"
#include "cenda/model_mesh.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <span>

namespace mason::editor::script {

namespace {

using Mesh = Handle<co_mesh, co_mesh_destroy>;

template <typename T>
std::vector<T> copied(const co_mesh* mesh, std::int32_t which) {
    const void* data = nullptr;
    const std::int64_t n = co_mesh_array(mesh, which, &data);
    const T* const from = static_cast<const T*>(data);
    return n > 0 ? std::vector<T>(from, from + n) : std::vector<T>();
}

std::int32_t size32(std::size_t n) { return static_cast<std::int32_t>(n); }

constexpr std::pair<const char*, Vec3> kDirections[] = {
    {"+x", {1, 0, 0}}, {"-x", {-1, 0, 0}}, {"+y", {0, 1, 0}}, {"-y", {0, -1, 0}}, {"+z", {0, 0, 1}}, {"-z", {0, 0, -1}},
    {"up", {0, 1, 0}}, {"down", {0, -1, 0}}, {"north", {0, 0, -1}}, {"south", {0, 0, 1}}, {"east", {1, 0, 0}}, {"west", {-1, 0, 0}},
};

// A matrix of the engine, with what JOML knows about it: that decides how it computes, and here the last bit decides whether a face counts.
struct World {
    enum { identity = 4, translation = 8, rigid = 16 };
    float m[16];
    std::int32_t known;

    World(med_model* model, int part) : known(med_part_world(model, part, m)) {
        if (known < 0) refuse();
    }
    float at(int column, int row) const { return m[column * 4 + row]; }

    Vec3 point(const Vec3& p) const {
        if (known & identity) return p;
        if (known & translation) return {p[0] + at(3, 0), p[1] + at(3, 1), p[2] + at(3, 2)};
        Vec3 out;
        for (int r = 0; r < 3; ++r) out[static_cast<std::size_t>(r)] = at(0, r) * p[0] + (at(1, r) * p[1] + (at(2, r) * p[2] + at(3, r)));
        return out;
    }

    // Column by column, what normals are turned by.
    std::array<Vec3, 3> normals() const {
        if (known & rigid) return {Vec3{at(0, 0), at(0, 1), at(0, 2)}, Vec3{at(1, 0), at(1, 1), at(1, 2)}, Vec3{at(2, 0), at(2, 1), at(2, 2)}};
        const float m00 = at(0, 0), m01 = at(0, 1), m02 = at(0, 2), m10 = at(1, 0), m11 = at(1, 1), m12 = at(1, 2), m20 = at(2, 0), m21 = at(2, 1), m22 = at(2, 2);
        const float s = 1.0f / ((m00 * m11 - m01 * m10) * m22 + (m02 * m10 - m00 * m12) * m21 + (m01 * m12 - m02 * m11) * m20);
        return {Vec3{(m11 * m22 - m21 * m12) * s, (m20 * m12 - m10 * m22) * s, (m10 * m21 - m20 * m11) * s},
                Vec3{(m21 * m02 - m01 * m22) * s, (m00 * m22 - m20 * m02) * s, (m20 * m01 - m00 * m21) * s},
                Vec3{(m01 * m12 - m02 * m11) * s, (m02 * m10 - m00 * m12) * s, (m00 * m11 - m01 * m10) * s}};
    }
};

struct Bounds {
    Vec3 low{HUGE_VALF, HUGE_VALF, HUGE_VALF}, high{-HUGE_VALF, -HUGE_VALF, -HUGE_VALF};
    void add(const Vec3& p) {
        for (std::size_t k = 0; k < 3; ++k) low[k] = std::min(low[k], p[k]), high[k] = std::max(high[k], p[k]);
    }
    bool empty() const { return low[0] == HUGE_VALF; }
    Value value() const { return Array{numbers(std::span<const float>(low)), numbers(std::span<const float>(high))}; }
};

Bounds in_world(med_model* model, int part, const PartGeometry& g) {
    Bounds own, out;
    for (int i = 0; i < g.vertex_count(); ++i) own.add(g.vertex(i));
    const World world(model, part);
    for (int i = 0; i < 8; ++i) out.add(world.point({(i & 1 ? own.high : own.low)[0], (i & 2 ? own.high : own.low)[1], (i & 4 ? own.high : own.low)[2]}));
    return out;
}

}  // namespace

void refuse() {
    const std::string why = med_last_error();
    throw std::runtime_error(why.empty() ? "the engine refused it" : why);
}

Vec3 PartGeometry::vertex(int i) const {
    const auto at = static_cast<std::size_t>(i) * 3;
    return {positions[at], positions[at + 1], positions[at + 2]};
}

void PartGeometry::count_faces() {
    face_count = 0;
    for (const std::int32_t f : faces) face_count = std::max(face_count, f + 1);
}

med_geometry PartGeometry::view() const {
    med_geometry g{};
    g.positions = positions.data();
    g.uvs = has_uvs ? uvs.data() : nullptr;
    g.indices = indices.data();
    g.triangle_faces = has_faces ? faces.data() : nullptr;
    g.vertex_count = vertex_count();
    g.index_count = size32(indices.size());
    g.triangle_count = has_faces ? size32(faces.size()) : 0;
    g.face_count = face_count;
    return g;
}

PartGeometry PartGeometry::of(const med_model* model, int part) {
    med_geometry g{};
    if (med_part_geometry(model, part, &g) != MED_OK) refuse();
    PartGeometry out;
    if (g.positions) out.positions.assign(g.positions, g.positions + g.vertex_count * 3);
    if (g.indices) out.indices.assign(g.indices, g.indices + g.index_count);
    if ((out.has_uvs = g.uvs != nullptr)) out.uvs.assign(g.uvs, g.uvs + g.vertex_count * 2);
    if ((out.has_faces = g.triangle_faces != nullptr)) out.faces.assign(g.triangle_faces, g.triangle_faces + g.triangle_count);
    out.face_count = g.face_count;
    return out;
}

// ---- A part to edit ------------------------------------------------------------------------------------------------------------

PartMesh::PartMesh(const PartGeometry& from) : model_(med_create(MED_PARTS_ONLY)), vertex_of_(static_cast<std::size_t>(from.vertex_count()), -1) {
    if (!model_) refuse();
    if (from.positions.size() < 9 || from.indices.size() < 3) return;
    if (med_import(model_.get(), from.positions.data(), from.vertex_count(), from.has_uvs ? from.uvs.data() : nullptr, from.has_uvs ? size32(from.uvs.size()) : 0,
                   from.indices.data(), size32(from.indices.size()), from.has_faces ? from.faces.data() : nullptr,
                   from.has_faces ? size32(from.faces.size()) : 0) < MED_NONE) {
        refuse();
    }
    const void *offsets = nullptr, *vertices = nullptr;
    const std::int64_t n = med_array(model_.get(), MED_SOUP_OFFSETS, &offsets);
    med_array(model_.get(), MED_SOUP_VERTICES, &vertices);
    const auto* const at = static_cast<const std::int32_t*>(offsets);
    for (std::int32_t v = 0; v + 1 < n; ++v) {
        for (std::int32_t i = at[v]; i < at[v + 1]; ++i) vertex_of_[static_cast<std::size_t>(static_cast<const std::int32_t*>(vertices)[i])] = v;
    }
}

int PartMesh::vertex_of(int in_part) const {
    return in_part < 0 || in_part >= vertices_in_part() ? -1 : vertex_of_[static_cast<std::size_t>(in_part)];
}

PartMesh::Flat PartMesh::flatten() const {
    const Mesh mesh(med_derive_with(model_.get(), nullptr, CO_MESH_STAGE_RENDER));
    if (!mesh) refuse();
    Flat out;
    PartGeometry& g = out.geometry;
    g.positions = copied<float>(mesh.get(), CO_MESH_A_CORNER_POSITIONS);
    g.uvs = copied<float>(mesh.get(), CO_MESH_A_CORNER_UVS);
    g.indices = copied<std::int32_t>(mesh.get(), CO_MESH_A_TRI_INDICES);
    g.faces = copied<std::int32_t>(mesh.get(), CO_MESH_A_TRI_FACE_IDS);
    g.has_uvs = g.has_faces = true;
    if (g.positions.empty() || g.indices.empty()) {
        throw CommandError("Edit produced an empty mesh", "the operation removed all faces; undo or rebuild the part");
    }
    for (const std::int32_t f : g.faces) out.now[f] = 0;
    int next = 0;
    for (auto& [face, now] : out.now) now = next++;
    for (std::int32_t& f : g.faces) f = out.now.at(f);
    g.count_faces();
    return out;
}

// ---- Faces by direction --------------------------------------------------------------------------------------------------------

Ints faces_towards(med_model* model, int part, const std::string& name, const Text& direction) {
    std::string wanted = trimmed(direction.value_or(""));
    std::ranges::transform(wanted, wanted.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; });
    const auto towards = std::ranges::find(kDirections, wanted, [](const auto& d) { return std::string_view(d.first); });
    if (towards == std::end(kDirections)) {
        std::string all;
        for (const auto& d : kDirections) all += (all.empty() ? "" : ", ") + std::string(d.first);
        throw CommandError("Unknown facing direction '" + direction.value_or("null") + "'", "valid directions: " + all);
    }
    const PartGeometry g = PartGeometry::of(model, part);
    if (g.positions.empty() && g.indices.empty()) throw CommandError("Part '" + name + "' has no geometry");

    // By area, in the order the faces come.
    std::vector<std::pair<int, Vec3>> normals;
    std::map<int, std::size_t> place;
    for (int t = 0; t < g.triangle_count(); ++t) {
        const auto corner = [&](int c) { return g.vertex(g.indices[static_cast<std::size_t>(t * 3 + c)]); };
        const Vec3 a = corner(0), b = corner(1), c = corner(2);
        const Vec3 u{b[0] - a[0], b[1] - a[1], b[2] - a[2]}, v{c[0] - a[0], c[1] - a[1], c[2] - a[2]};
        const Vec3 n{u[1] * v[2] + -u[2] * v[1], u[2] * v[0] + -u[0] * v[2], u[0] * v[1] + -u[1] * v[0]};
        const auto [at, made] = place.try_emplace(g.face_of(t), normals.size());
        if (made) normals.push_back({at->first, {}});
        for (std::size_t k = 0; k < 3; ++k) normals[at->second].second[k] += n[k];
    }

    const std::array<Vec3, 3> turned = World(model, part).normals();
    const Vec3& d = towards->second;
    const float least = static_cast<float>(std::cos(kFacingDegrees * 0.017453292519943295));
    Ints out;
    for (const auto& [face, n] : normals) {
        if (n[0] * n[0] + (n[1] * n[1] + n[2] * n[2]) < 1e-12f) continue;
        Vec3 w;
        for (std::size_t k = 0; k < 3; ++k) w[k] = turned[0][k] * n[0] + (turned[1][k] * n[1] + turned[2][k] * n[2]);
        const float s = 1.0f / static_cast<float>(std::sqrt(static_cast<double>(w[0] * w[0] + (w[1] * w[1] + w[2] * w[2]))));
        if (w[0] * s * d[0] + (w[1] * s * d[1] + w[2] * s * d[2]) >= least) out.push_back(face);
    }
    return out;
}

// ---- The whole model ------------------------------------------------------------------------------------------------------------

Value summary(med_model* model) {
    struct Row {
        std::string id, name, parent;
    };
    std::vector<Row> rows;
    const int count = med_part_count(model);
    for (int i = 0; i < count; ++i) {
        med_part p{};
        if (med_part_at(model, i, &p) != MED_OK) refuse();
        rows.push_back({p.id, p.name ? p.name : "", p.parent ? p.parent : ""});
    }
    int vertices = 0, triangles = 0, faces = 0;
    Bounds all;
    Array parts;
    for (int i = 0; i < count; ++i) {
        const Row& row = rows[static_cast<std::size_t>(i)];
        const PartGeometry g = PartGeometry::of(model, i);
        vertices += g.vertex_count(), triangles += g.triangle_count(), faces += g.face_count;
        Object out{{"name", row.name}, {"verts", g.vertex_count()}, {"faces", g.face_count}};
        if (g.vertex_count() > 0) {
            const Bounds box = in_world(model, i, g);
            all.add(box.low), all.add(box.high);
            out.emplace_back("bbox", box.value());
        }
        if (const auto parent = std::ranges::find(rows, row.parent, &Row::id); !row.parent.empty() && parent != rows.end()) out.emplace_back("parent", parent->name);
        parts.emplace_back(std::move(out));
    }
    // The default material is always there and does not count.
    Object out{{"totals", Object{{"parts", count}, {"vertices", vertices}, {"triangles", triangles}, {"faces", faces}, {"materials", std::max(0, med_material_count(model) - 1)}}}};
    if (!all.empty()) out.emplace_back("bbox", all.value());
    out.emplace_back("parts", std::move(parts));
    return out;
}

}  // namespace mason::editor::script
