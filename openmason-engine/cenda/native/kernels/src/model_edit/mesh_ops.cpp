#include "mesh_ops.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace mason::edit {

using namespace cenda::model;

namespace {

// Where the edge a-b starts in a loop, whichever way it runs there; -1 = it does not have it.
int32_t edge_at(std::span<const int32_t> loop, int32_t a, int32_t b) {
    const size_t n = loop.size();
    for (size_t i = 0; i < n; ++i) {
        const int32_t v = loop[i], w = loop[(i + 1) % n];
        if ((v == a && w == b) || (v == b && w == a)) return size32(i);
    }
    return -1;
}

int32_t index_of(std::span<const int32_t> loop, int32_t v) {
    const auto it = std::find(loop.begin(), loop.end(), v);
    return it == loop.end() ? -1 : size32(static_cast<size_t>(it - loop.begin()));
}

// A copy that survives edits to the mesh.
struct Polygon {
    int32_t id;
    std::vector<int32_t> loop;
    std::vector<float> uvs;  // empty = none
    const float* uv_data() const { return uvs.empty() ? nullptr : uvs.data(); }
};

Polygon copy_of(const EditMesh& mesh, const EditMesh::Face& f) {
    const auto loop = mesh.loop(f);
    const auto uvs = mesh.uvs(f);
    return {f.id, {loop.begin(), loop.end()}, {uvs.begin(), uvs.end()}};
}

template <typename Wanted>
std::vector<Polygon> polygons(const EditMesh& mesh, Wanted&& wanted) {
    std::vector<Polygon> out;
    mesh.each([&](const EditMesh::Face& f) {
        if (wanted(mesh.loop(f))) out.push_back(copy_of(mesh, f));
    });
    return out;
}

// Quads from each edge of `outer` to the same edge of `inner`.
std::vector<int32_t> join(EditMesh& mesh, const std::vector<int32_t>& outer, const std::vector<int32_t>& inner) {
    const size_t n = outer.size();
    std::vector<int32_t> quads;
    for (size_t i = 0; i < n; ++i) {
        const size_t j = (i + 1) % n;
        const int32_t quad[4] = {outer[i], outer[j], inner[j], inner[i]};
        quads.push_back(mesh.add_face(-1, quad, nullptr));
    }
    return quads;
}

}  // namespace

int32_t vertex_near(const EditMesh& mesh, V3 p) {
    for (int32_t v = 0; v < mesh.vertex_count(); ++v) {
        if (jlensq(mesh.position(v) - p) < kMatchEpsilon * kMatchEpsilon) return v;
    }
    return MED_NONE;
}

Subdivided subdivide_edge(EditMesh& mesh, int32_t a, int32_t b, float t) {
    if (a == b || !mesh.has_vertex(a) || !mesh.has_vertex(b)) return {};
    const auto faces = polygons(mesh, [&](auto loop) { return edge_at(loop, a, b) >= 0; });
    if (faces.empty()) return {};

    const float along = jclamp(t, 0.001f, 0.999f);
    const V3 from = mesh.position(a), to = mesh.position(b);
    Subdivided out;
    out.vertex = mesh.add_vertex((to - from) * along + from);
    for (const Polygon& face : faces) {
        const auto i = static_cast<size_t>(edge_at(face.loop, a, b));
        const size_t j = (i + 1) % face.loop.size();
        const float here = face.loop[i] == a ? along : 1.0f - along;
        Polygon with{face.id, {}, {}};
        for (size_t c = 0; c < face.loop.size(); ++c) {
            with.loop.push_back(face.loop[c]);
            if (c == i) with.loop.push_back(out.vertex);
            if (face.uvs.empty()) continue;
            const float* uv = face.uvs.data();
            with.uvs.insert(with.uvs.end(), {uv[c * 2], uv[c * 2 + 1]});
            if (c != i) continue;
            with.uvs.insert(with.uvs.end(), {uv[i * 2] + (uv[j * 2] - uv[i * 2]) * here,
                                             uv[i * 2 + 1] + (uv[j * 2 + 1] - uv[i * 2 + 1]) * here});
        }
        mesh.set_loop(face.id, with.loop, with.uv_data());
        out.faces.push_back(face.id);
    }
    return out;
}

namespace {

// Where the edge p-q lies across a polygon, and whether its texture is divided along u by it.
std::pair<float, bool> across(const std::vector<V3>& outline, V3 p, V3 q) {
    V3 tangent, bitangent;
    if (!tangent_frame(newell_double(outline.data(), size32(outline.size())), tangent, bitangent)) return {0.5f, true};
    const V3 ref = outline[0];
    auto along = [&](V3 v, V3 axis) {
        return (v.x - ref.x) * axis.x + (v.y - ref.y) * axis.y + (v.z - ref.z) * axis.z;
    };
    const bool along_u =
        std::fabs(along(q, bitangent) - along(p, bitangent)) >= std::fabs(along(q, tangent) - along(p, tangent));
    const V3 axis = along_u ? tangent : bitangent;
    float lo = std::numeric_limits<float>::max(), hi = -lo;
    for (V3 v : outline) {
        lo = jmin(lo, along(v, axis));
        hi = jmax(hi, along(v, axis));
    }
    const float range = hi - lo;
    const float t = range > kPositionEpsilon ? ((along(p, axis) + along(q, axis)) / 2.0f - lo) / range : 0.5f;
    return {jclamp(t, 0.0f, 1.0f), along_u};
}

}  // namespace

std::vector<Split> split_faces(EditMesh& mesh, int32_t a, int32_t b) {
    std::vector<Split> out;
    if (a == b || !mesh.has_vertex(a) || !mesh.has_vertex(b)) return out;
    const auto faces = polygons(mesh, [&](auto loop) {
        return index_of(loop, a) >= 0 && index_of(loop, b) >= 0 && edge_at(loop, a, b) < 0;
    });
    for (const Polygon& face : faces) {
        const auto [t, along_u] = across(mesh.outline(*mesh.face(face.id)), mesh.position(a), mesh.position(b));
        // From one vertex round to the other, both included.
        auto half = [&](int32_t from, int32_t to) {
            const size_t n = face.loop.size();
            const auto i = static_cast<size_t>(index_of(face.loop, from)), j = static_cast<size_t>(index_of(face.loop, to));
            Polygon part{face.id, {}, {}};
            for (size_t k = 0; k < (j + n - i) % n + 1; ++k) {
                const size_t c = (i + k) % n;
                part.loop.push_back(face.loop[c]);
                if (!face.uvs.empty()) part.uvs.insert(part.uvs.end(), {face.uvs[c * 2], face.uvs[c * 2 + 1]});
            }
            return part;
        };
        const Polygon first = half(a, b), second = half(b, a);
        mesh.set_loop(face.id, first.loop, first.uv_data());
        out.push_back({face.id, mesh.add_face(-1, second.loop, second.uv_data()), t, along_u});
    }
    return out;
}

Merged merge_vertices(EditMesh& mesh, int32_t keep, std::span<const int32_t> others) {
    Merged out;
    if (!mesh.has_vertex(keep)) return out;
    std::vector<bool> merged(static_cast<size_t>(mesh.vertex_count()), false);
    for (int32_t v : others) {
        if (v == keep || !mesh.has_vertex(v) || merged[static_cast<size_t>(v)]) continue;
        merged[static_cast<size_t>(v)] = true;
        ++out.count;
    }
    if (out.count == 0) return out;

    const auto faces = polygons(mesh, [&](auto loop) {
        return std::any_of(loop.begin(), loop.end(), [&](int32_t v) { return merged[static_cast<size_t>(v)]; });
    });
    for (const Polygon& face : faces) {
        // An edge between merged vertices loses its second corner.
        std::vector<int32_t> loop;
        std::vector<float> uvs;
        for (size_t i = 0; i < face.loop.size(); ++i) {
            const int32_t v = merged[static_cast<size_t>(face.loop[i])] ? keep : face.loop[i];
            if (!loop.empty() && loop.back() == v) continue;
            loop.push_back(v);
            if (!face.uvs.empty()) uvs.insert(uvs.end(), {face.uvs[i * 2], face.uvs[i * 2 + 1]});
        }
        while (loop.size() > 1 && loop.front() == loop.back()) {
            loop.pop_back();
            if (!uvs.empty()) uvs.resize(uvs.size() - 2);
        }
        if (mesh.objection(loop).empty()) {
            mesh.set_loop(face.id, loop, uvs.empty() ? nullptr : uvs.data());
            out.rewritten.push_back(face.id);
        } else {  // two vertices left, or a loop that touches itself
            mesh.remove_face(face.id);
            out.dropped.push_back(face.id);
        }
    }
    return out;
}

std::vector<int32_t> scale_faces(EditMesh& mesh, std::span<const int32_t> faces, float factor, const float* pivot) {
    std::vector<int32_t> moved;
    std::vector<bool> seen(static_cast<size_t>(mesh.vertex_count()), false);
    V3 centre{0, 0, 0};
    float total = 0.0f;
    for (int32_t id : faces) {
        const EditMesh::Face* face = mesh.face(id);
        if (face == nullptr) continue;
        for (int32_t v : mesh.loop(*face)) {
            if (!seen[static_cast<size_t>(v)]) moved.push_back(v);
            seen[static_cast<size_t>(v)] = true;
        }
        const std::vector<V3> outline = mesh.outline(*face);
        V3 middle{0, 0, 0};
        for (V3 p : outline) middle = middle + p;
        const float area = jlength(newell_double(outline.data(), face->count)) * 0.5f;
        centre = centre + jdiv(middle, static_cast<float>(face->count)) * area;
        total += area;
    }
    if (moved.empty()) return moved;

    if (pivot != nullptr) {
        centre = at(pivot, 0);
    } else if (total > 1e-12f) {
        centre = jdiv(centre, total);
    } else {  // no area at all: the middle of the vertices
        centre = {0, 0, 0};
        for (int32_t v : moved) centre = centre + mesh.position(v);
        centre = jdiv(centre, static_cast<float>(moved.size()));
    }
    for (int32_t v : moved) mesh.move(v, (mesh.position(v) - centre) * factor + centre);
    return moved;
}

std::vector<Ringed> inset_faces(EditMesh& mesh, std::span<const int32_t> faces, float amount) {
    std::vector<Ringed> out;
    if (!(amount > 0.0f)) return out;
    for (int32_t id : faces) {
        const EditMesh::Face* face = mesh.face(id);
        if (face == nullptr) continue;
        const std::vector<int32_t> loop = copy_of(mesh, *face).loop;
        const std::vector<V3> outline = mesh.outline(*face);
        const size_t n = loop.size();
        V3 normal = newell_double(outline.data(), size32(n));
        if (jlensq(normal) < kDegenerateSq) continue;
        normal = jnormalize(normal);

        std::vector<int32_t> inner;
        for (size_t i = 0; i < n; ++i) {
            const V3 p = outline[i];
            // Into the face from the edges before and after the corner. The corner goes along the middle of the two, further where
            // it is sharp, so that both borders are `amount` wide.
            V3 in = jcross(normal, p - outline[(i + n - 1) % n]);
            V3 next = jcross(normal, outline[(i + 1) % n] - p);
            V3 to = p;
            if (!(jlensq(in) < kDegenerateSq || jlensq(next) < kDegenerateSq)) {
                in = jnormalize(in);
                next = jnormalize(next);
                V3 middle = in + next;
                const float length = jlength(middle);
                if (!(length < kDegenerateNormalEpsilon)) {
                    middle = jdiv(middle, length);
                    const float cosine = jdot(middle, in);
                    to = middle * (cosine > kDegenerateNormalEpsilon ? amount / cosine : amount) + p;
                }
            }
            inner.push_back(mesh.add_vertex(to));
        }
        mesh.set_loop(id, inner, nullptr);  // another shape: its own UVs no longer fit
        out.push_back({id, join(mesh, loop, inner), inner});
    }
    return out;
}

std::vector<Ringed> extrude_faces(EditMesh& mesh, std::span<const int32_t> faces, float offset) {
    std::vector<Ringed> out;
    for (int32_t id : faces) {
        const EditMesh::Face* face = mesh.face(id);
        if (face == nullptr) continue;
        const Polygon old = copy_of(mesh, *face);
        const std::vector<V3> outline = mesh.outline(*face);
        const V3 normal = newell_double(outline.data(), size32(outline.size()));
        if (jlensq(normal) < kDegenerateSq) continue;
        const V3 step = jnormalize(normal) * offset;

        std::vector<int32_t> cap;
        for (V3 p : outline) cap.push_back(mesh.add_vertex(p + step));
        mesh.set_loop(id, cap, old.uv_data());
        out.push_back({id, join(mesh, old.loop, cap), cap});
    }
    return out;
}

}  // namespace mason::edit
