// Walks over a derived mesh's topology.
#include "common.hpp"
#include "topology.hpp"

#include <algorithm>

namespace mason::edit {

namespace {

struct Topology {
    explicit Topology(const co_mesh* mesh)
        : slots(view<int32_t>(mesh, CO_MESH_A_FACE_SLOTS)),
          offsets(view<int32_t>(mesh, CO_MESH_A_LOOP_OFFSETS)),
          loops(view<int32_t>(mesh, CO_MESH_A_LOOP_VERTICES)),
          corner_edges(view<int32_t>(mesh, CO_MESH_A_CORNER_EDGES)),
          edge_ends(view<int32_t>(mesh, CO_MESH_A_EDGE_VERTICES)),
          edge_face_offsets(view<int32_t>(mesh, CO_MESH_A_EDGE_FACE_OFFSETS)),
          edge_faces(view<int32_t>(mesh, CO_MESH_A_EDGE_FACES)),
          vertex_edge_offsets(view<int32_t>(mesh, CO_MESH_A_VERTEX_EDGE_OFFSETS)),
          vertex_edges(view<int32_t>(mesh, CO_MESH_A_VERTEX_EDGES)),
          vertex_face_offsets(view<int32_t>(mesh, CO_MESH_A_VERTEX_FACE_OFFSETS)),
          vertex_faces(view<int32_t>(mesh, CO_MESH_A_VERTEX_FACES)),
          adjacent_offsets(view<int32_t>(mesh, CO_MESH_A_FACE_ADJ_OFFSETS)),
          adjacent(view<int32_t>(mesh, CO_MESH_A_FACE_ADJ)) {}

    static std::span<const int32_t> row(std::span<const int32_t> offsets, std::span<const int32_t> values, int32_t r) {
        if (r < 0 || static_cast<size_t>(r) + 1 >= offsets.size()) return {};
        const auto from = static_cast<size_t>(offsets[static_cast<size_t>(r)]);
        return values.subspan(from, static_cast<size_t>(offsets[static_cast<size_t>(r) + 1]) - from);
    }
    int32_t slot(int32_t face) const { return face >= 0 && face < size32(slots.size()) ? slots[static_cast<size_t>(face)] : -1; }
    std::span<const int32_t> loop(int32_t face) const { return row(offsets, loops, slot(face)); }
    std::span<const int32_t> edges(int32_t face) const { return row(offsets, corner_edges, slot(face)); }
    std::span<const int32_t> faces_at(int32_t edge) const { return row(edge_face_offsets, edge_faces, edge); }
    std::span<const int32_t> edges_of(int32_t vertex) const { return row(vertex_edge_offsets, vertex_edges, vertex); }
    std::span<const int32_t> faces_of(int32_t vertex) const { return row(vertex_face_offsets, vertex_faces, vertex); }
    std::span<const int32_t> neighbours(int32_t face) const { return row(adjacent_offsets, adjacent, face); }

    int32_t edge_count() const { return size32(edge_ends.size() / 2); }
    int32_t other_end(int32_t edge, int32_t vertex) const {
        const int32_t a = edge_ends[static_cast<size_t>(edge) * 2], b = edge_ends[static_cast<size_t>(edge) * 2 + 1];
        return a == vertex ? b : a;
    }
    // The face across an edge; -1 at a border and where more than two meet.
    int32_t across(int32_t edge, int32_t face) const {
        const auto f = faces_at(edge);
        if (f.size() != 2) return -1;
        return f[0] == face ? f[1] : f[1] == face ? f[0] : -1;
    }
    // The edge `step` places on from another in a quad; -1 when the face is none.
    int32_t in_quad(int32_t face, int32_t edge, int32_t step) const {
        const auto e = edges(face);
        if (e.size() != 4) return -1;
        const auto i = std::ranges::find(e, edge) - e.begin();
        return i < 4 ? e[static_cast<size_t>((i + step + 4) % 4)] : -1;
    }
    int32_t edge_between(int32_t a, int32_t b) const {
        for (int32_t e : edges_of(a)) {
            if (other_end(e, a) == b) return e;
        }
        return -1;
    }

    std::span<const int32_t> slots, offsets, loops, corner_edges, edge_ends, edge_face_offsets, edge_faces, vertex_edge_offsets,
        vertex_edges, vertex_face_offsets, vertex_faces, adjacent_offsets, adjacent;
};

using Ids = std::vector<int32_t>;

// Collects what `next` gives until it stops (-1), comes back to `start` (true: a closed walk) or meets itself.
template <typename Next>
bool walk(int32_t start, Next&& next, Ids& out) {
    for (int32_t id = next(); id >= 0; id = next()) {
        if (id == start) return true;
        if (std::ranges::find(out, id) != out.end()) break;
        out.push_back(id);
    }
    return false;
}

// Both ways from `start`, as one list. A closed walk needs only the first, and begins with `start`.
template <typename Walk>
Ids both_ways(int32_t start, Walk&& ways) {
    Ids forward, backward;
    if (!ways(0, forward)) ways(1, backward);
    Ids out(backward.rbegin(), backward.rend());
    out.push_back(start);
    out.insert(out.end(), forward.begin(), forward.end());
    return out;
}

}  // namespace

Ids edge_loop(const co_mesh* mesh, int32_t edge) {
    const Topology t(mesh);
    if (edge < 0 || edge >= t.edge_count()) return {};
    return both_ways(edge, [&](size_t way, Ids& out) {
        const auto faces = t.faces_at(edge);
        if (way >= faces.size()) return false;
        int32_t here = edge, face = faces[way];
        return walk(edge, [&] {
            here = t.in_quad(face, here, 2);
            if (here >= 0) face = t.across(here, face);
            return here;
        }, out);
    });
}

Ids edge_ring(const co_mesh* mesh, int32_t edge) {
    const Topology t(mesh);
    if (edge < 0 || edge >= t.edge_count()) return {};
    return both_ways(edge, [&](size_t way, Ids& out) {
        const auto faces = t.faces_at(edge);
        if (way >= faces.size()) return false;
        const int32_t step = way == 0 ? 1 : -1;
        int32_t here = edge, face = faces[way];
        return walk(edge, [&] {
            const int32_t side = t.in_quad(face, here, step);
            if (side < 0) return -1;
            const int32_t next = t.across(side, face);
            here = t.in_quad(next, side, step);
            if (here >= 0) face = t.across(here, next);
            return here;
        }, out);
    });
}

Ids face_loop(const co_mesh* mesh, int32_t face, int32_t edge) {
    const Topology t(mesh);
    const int32_t opposite = t.in_quad(face, edge, 2);
    if (opposite < 0) return {};
    return both_ways(face, [&](size_t way, Ids& out) {
        int32_t here = face, cross = way == 0 ? edge : opposite;
        return walk(face, [&] {
            if (cross < 0) return -1;
            const int32_t next = t.across(cross, here);
            if (next == face) return next;
            cross = t.in_quad(next, cross, 2);
            here = next;
            return cross >= 0 ? next : -1;
        }, out);
    });
}

Ids vertex_ring(const co_mesh* mesh, int32_t vertex) {
    const Topology t(mesh);
    const auto faces = t.faces_of(vertex);
    if (faces.empty()) return {};
    auto around = [&](int32_t face, size_t back) {  // the vertex after this one in the face, or before it
        const auto loop = t.loop(face);
        const auto i = static_cast<size_t>(std::ranges::find(loop, vertex) - loop.begin());
        return loop[(i + (back != 0 ? loop.size() - 1 : 1)) % loop.size()];
    };
    // At a border, begin with the face nothing comes before.
    Ids borders;
    for (int32_t e : t.edges_of(vertex)) {
        if (t.faces_at(e).size() == 1) borders.push_back(e);
    }
    int32_t face = faces[0];
    if (!borders.empty()) {
        face = t.faces_at(borders.front())[0];
        if (around(face, 1) != t.other_end(borders.front(), vertex) && borders.size() > 1) face = t.faces_at(borders.back())[0];
    }
    const int32_t first = face;
    Ids out, seen;
    while (face >= 0 && std::ranges::find(seen, face) == seen.end()) {
        seen.push_back(face);
        out.push_back(around(face, 0));
        face = t.across(t.edge_between(vertex, out.back()), face);
    }
    if (!borders.empty()) out.push_back(around(first, 1));
    return out;
}

Ids border_chain(const co_mesh* mesh, int32_t vertex) {
    const Topology t(mesh);
    auto border = [&](int32_t v, int32_t not_this) {
        for (int32_t e : t.edges_of(v)) {
            if (e != not_this && t.faces_at(e).size() == 1) return e;
        }
        return -1;
    };
    Ids out;
    int32_t here = vertex;
    for (int32_t e = border(vertex, -1); e >= 0; e = border(here, e)) {
        if (out.empty()) out.push_back(vertex);
        here = t.other_end(e, here);
        if (std::ranges::find(out, here) != out.end()) break;
        out.push_back(here);
    }
    return out;
}

int32_t face_islands(const co_mesh* mesh, Ids& out) {
    const Topology t(mesh);
    out.assign(t.slots.size(), -1);
    int32_t islands = 0;
    for (int32_t face = 0; face < size32(out.size()); ++face) {
        if (out[static_cast<size_t>(face)] >= 0 || t.neighbours(face).empty()) continue;
        Ids reached{face};
        out[static_cast<size_t>(face)] = islands;
        while (!reached.empty()) {
            const int32_t here = reached.back();
            reached.pop_back();
            for (int32_t next : t.neighbours(here)) {
                if (std::exchange(out[static_cast<size_t>(next)], islands) != islands) reached.push_back(next);
            }
        }
        ++islands;
    }
    return islands;
}

float face_bend(const co_mesh* mesh, int32_t face) {
    const auto loop = Topology(mesh).loop(face);
    if (loop.empty()) return -1.0f;
    const V3 normal = at(view<float>(mesh, CO_MESH_A_FACE_NORMALS).data(), face);
    if (loop.size() == 3 || cenda::model::jlensq(normal) < kDegenerateSq) return 0.0f;
    const V3 centre = at(view<float>(mesh, CO_MESH_A_FACE_CENTROIDS).data(), face);
    float furthest = 0.0f;
    for (int32_t v : loop) {
        const V3 d = at(view<float>(mesh, CO_MESH_A_VERTEX_POSITIONS).data(), v) - centre;
        furthest = std::max(furthest, std::fabs(d.x * normal.x + d.y * normal.y + d.z * normal.z));
    }
    return furthest;
}

}  // namespace mason::edit
