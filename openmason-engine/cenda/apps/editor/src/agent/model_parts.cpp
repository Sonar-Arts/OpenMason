#include "agent/model_parts.hpp"

#include "agent/args.hpp"
#include "agent/json_text.hpp"
#include "omformat/omo.hpp"

#include <algorithm>
#include <limits>
#include <set>

namespace mason::editor::agent {

namespace {

constexpr float kFar = std::numeric_limits<float>::infinity();

struct Box {
    std::array<float, 3> low{kFar, kFar, kFar}, high{-kFar, -kFar, -kFar};

    void take(const std::array<float, 3>& p) {
        for (std::size_t i = 0; i < 3; ++i) low[i] = std::min(low[i], p[i]), high[i] = std::max(high[i], p[i]);
    }
    Value value() const { return low[0] == kFar ? Value() : Value(Array{exact(low), exact(high)}); }
};

std::array<float, 3> placed(const float m[16], const std::array<float, 3>& p) {
    std::array<float, 3> out{};
    for (std::size_t i = 0; i < 3; ++i) out[i] = m[i] * p[0] + (m[4 + i] * p[1] + (m[8 + i] * p[2] + m[12 + i]));
    return out;
}

// Around the corners of its own box, where they are in the model.
Box box_of(med_model* m, const PartMesh& p) {
    Box own, out;
    const auto xyz = p.positions();
    for (std::size_t i = 0; i + 2 < xyz.size(); i += 3) own.take({xyz[i], xyz[i + 1], xyz[i + 2]});
    if (xyz.empty()) return out;
    float world[16];
    if (med_part_world(m, p.place, world) < 0) throw std::runtime_error(med_last_error());
    for (unsigned corner = 0; corner < 8; ++corner) {
        std::array<float, 3> at{};
        for (std::size_t i = 0; i < 3; ++i) at[i] = corner >> i & 1u ? own.high[i] : own.low[i];
        out.take(placed(world, at));
    }
    return out;
}

}  // namespace

PartMesh part_mesh(const med_model* m, std::size_t place) {
    PartMesh out;
    out.place = static_cast<std::int32_t>(place);
    if (med_part_at(m, out.place, &out.part) != MED_OK || med_part_geometry(m, out.place, &out.geometry) != MED_OK) throw std::runtime_error(med_last_error());
    return out;
}

PartPoints::PartPoints(med_model* m, const med_part& part) : points_(part.has_range ? static_cast<std::size_t>(part.vertex_count) : 0, -1) {
    const void *from = nullptr, *vertices = nullptr;
    const std::int64_t n = med_array(m, MED_SOUP_OFFSETS, &from), all = med_array(m, MED_SOUP_VERTICES, &vertices);
    if (n <= 0 || all <= 0) return;
    const auto* const at = static_cast<const std::int32_t*>(from);
    const auto* const of = static_cast<const std::int32_t*>(vertices);
    for (std::int32_t v = 0; v + 1 < n; ++v) {
        for (std::int32_t i = at[v]; i < at[v + 1]; ++i) {
            const std::int32_t own = of[i] - part.vertex_start;
            if (own >= 0 && static_cast<std::size_t>(own) < points_.size()) points_[static_cast<std::size_t>(own)] = v;
        }
    }
}

std::int32_t PartPoints::point_of(std::int32_t vertex) const {
    return vertex < 0 || static_cast<std::size_t>(vertex) >= points_.size() ? -1 : points_[static_cast<std::size_t>(vertex)];
}

std::int32_t PartPoints::first_at(std::int32_t point) const {
    const auto at = std::ranges::find(points_, point);
    return point < 0 || at == points_.end() ? -1 : static_cast<std::int32_t>(at - points_.begin());
}

std::vector<PartPoints::Row> PartPoints::with_same_point(std::span<const std::int32_t> vertices) const {
    std::map<std::int32_t, std::size_t> at_point, alone;
    for (std::size_t i = 0; i < vertices.size(); ++i) {
        const std::int32_t point = point_of(vertices[i]);
        (point < 0 ? alone[vertices[i]] : at_point[point]) = i;
    }
    std::vector<Row> out;
    for (const auto& [vertex, given] : alone) out.push_back({vertex, given});
    for (std::size_t v = 0; v < points_.size(); ++v) {
        if (const auto at = at_point.find(points_[v]); at != at_point.end()) out.push_back({static_cast<std::int32_t>(v), at->second});
    }
    std::ranges::sort(out, {}, &Row::vertex);
    return out;
}

Value part_view(const PartMesh& p) {
    return Object{{"id", p.part.id}, {"name", p.name()}, {"visible", p.part.visible != 0}, {"locked", p.part.locked != 0},
                  {"origin", exact(p.part.origin)}, {"position", exact(p.part.position)}, {"rotation", exact(p.part.rotation)}, {"scale", exact(p.part.scale)},
                  {"vertexCount", p.vertices()}, {"triangleCount", p.triangles()}};
}

Value part_row(const PartMesh& p) {
    return Object{{"name", p.name()}, {"id", p.part.id}, {"verts", p.vertices()}, {"tris", p.triangles()}, {"visible", p.part.visible != 0}};
}

std::vector<std::array<std::int32_t, 2>> edges_of(const PartMesh& p) {
    std::vector<std::array<std::int32_t, 2>> out;
    std::set<std::array<std::int32_t, 2>> seen;
    const auto corners = p.indices();
    for (std::size_t t = 0; t + 2 < corners.size(); t += 3) {
        for (std::size_t i = 0; i < 3; ++i) {
            const auto [low, high] = std::minmax(corners[t + i], corners[t + (i + 1) % 3]);
            if (seen.insert({low, high}).second) out.push_back({low, high});
        }
    }
    return out;
}

std::map<std::int32_t, std::vector<std::int32_t>> faces_of(const PartMesh& p) {
    std::map<std::int32_t, std::vector<std::int32_t>> out;
    const auto corners = p.indices();
    const auto faces = p.triangle_faces();
    for (std::size_t t = 0; t < faces.size(); ++t) {
        std::vector<std::int32_t>& own = out[faces[t]];
        for (const std::int32_t v : corners.subspan(t * 3, 3)) {
            if (!std::ranges::contains(own, v)) own.push_back(v);
        }
    }
    return out;
}

std::vector<std::int32_t> faces_in_model(const PartMesh& p, std::span<const int> faces) {
    std::vector<std::int32_t> out;
    for (const int f : faces) {
        if (f < 0 || f >= p.part.face_count) {
            throw Refusal("Local face id out of bounds: " + std::to_string(f) + " (part has " + std::to_string(p.part.face_count) + " faces)");
        }
        out.push_back(p.part.face_start + f);
    }
    return out;
}

ModelDigest model_digest(const MeshDocument& d) {
    const auto s = d.state();
    int vertices = 0, triangles = 0, faces = 0;
    Box all;
    Array rows;
    for (std::size_t i = 0; i < s->parts.size(); ++i) {
        const PartMesh p = part_mesh(d.model(), i);
        std::int32_t own = 0;
        for (const std::int32_t f : p.triangle_faces()) own = std::max(own, f + 1);
        vertices += p.geometry.vertex_count, triangles += p.geometry.index_count / 3, faces += own;
        const Box box = box_of(d.model(), p);
        if (p.geometry.vertex_count > 0) all.take(box.low), all.take(box.high);
        Fields row;
        row.add("name", p.name()).add("verts", p.geometry.vertex_count).add("faces", own);
        if (p.geometry.vertex_count > 0) row.add("bbox", box.value());
        if (const int parent = s->part(s->parts[i].parent); parent >= 0) row.add("parent", s->parts[static_cast<std::size_t>(parent)].name);
        rows.push_back(row);
    }
    return {Object{{"parts", static_cast<int>(rows.size())}, {"vertices", vertices}, {"triangles", triangles}, {"faces", faces},
                   {"materials", static_cast<int>(s->materials.size())}},
            all.value(), std::move(rows)};
}

std::string java_text(float number) { return cenda::omformat::omo::java_float(number); }

std::string stripped(std::string_view s) {
    const auto from = s.find_first_not_of(" \t\r\n"), to = s.find_last_not_of(" \t\r\n");
    return from == std::string_view::npos ? std::string() : std::string(s.substr(from, to - from + 1));
}

}  // namespace mason::editor::agent
