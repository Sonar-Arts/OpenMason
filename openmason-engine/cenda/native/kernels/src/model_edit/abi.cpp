// The C interface (mason/model_edit.h): arguments checked, exceptions turned into codes.
#include "model.hpp"
#include "topology.hpp"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstring>
#include <new>
#include <type_traits>

namespace mason::edit {
med_geometry shape(int32_t kind, const float* size);                                             // shapes.cpp
med_winding analyze_winding(const EditMesh& mesh, std::vector<med_face_winding>& out);  // winding.cpp
}  // namespace mason::edit

using namespace mason::edit;

// Bindings write these out by hand.
static_assert(sizeof(med_change) == 120 && offsetof(med_change, bake_ns) == 72);
static_assert(sizeof(med_material) == 48 && offsetof(med_material, name) == 40);
static_assert(sizeof(med_geometry) == 48 && sizeof(med_part) == 128 && offsetof(med_part, visible) == 80);
static_assert(offsetof(med_part, geometry_revision) == 120 && sizeof(med_part_skin) == 24 && sizeof(med_binding) == 32);
static_assert(sizeof(med_grown) == sizeof(Geometry::Grown) && offsetof(med_grown, t) == offsetof(Geometry::Grown, t));
static_assert(sizeof(med_shading_info) == 32 && offsetof(med_shading_info, key) == 24);
static_assert(sizeof(med_pose) == 40 && sizeof(med_winding) == 24 && sizeof(med_face_winding) == 36);

struct med_model : Model {
    using Model::Model;
    std::vector<med_face_winding> winding;
    std::vector<Shading::Summary> shadings;  // the strings of the last summary
};
struct med_snapshot : Snapshot {};

namespace {

thread_local std::string t_error;

// Runs a call. What it throws becomes a code (null for a pointer) and med_last_error.
template <typename F>
auto guarded(F&& body) -> decltype(body()) {
    using Result = decltype(body());
    int32_t code;
    try {
        t_error.clear();
        return body();
    } catch (const Refused& e) {
        t_error = e.what();
        code = e.code;
    } catch (const std::bad_alloc&) {
        t_error = "out of memory";
        code = MED_ERR_MEMORY;
    } catch (const std::exception& e) {
        t_error = e.what();
        code = MED_ERR_ARG;
    }
    if constexpr (std::is_pointer_v<Result>) {
        return nullptr;
    } else if constexpr (!std::is_void_v<Result>) {
        return static_cast<Result>(code);
    }
}

void need(bool ok, const char* what) {
    if (!ok) throw Refused(MED_ERR_ARG, what);
}

template <typename T>
std::span<const T> given(const T* data, int64_t count) {
    need(count >= 0 && (count == 0 || data != nullptr), "a null array, or a negative count");
    return {data, static_cast<size_t>(count)};
}

// An edit of the model, reported into the caller's change.
template <typename F>
int32_t edit_model(med_model* m, med_change* change, F&& body) {
    return guarded([&]() -> int32_t {
        need(m != nullptr, "no model");
        if (change != nullptr) *change = {};
        med_change unseen{};
        return body(change != nullptr ? *change : unseen);
    });
}

// The end of an operation: the mesh changed shape, or `textures` with it. Without a change it was only the mesh's.
Renumbering finish(Model& m, med_change* change, bool textures, const Edited& edited) {
    if (change == nullptr) return {};
    if (textures) change->flags |= MED_TEXTURES;
    return m.finish(edited, *change);
}

Edited edited_faces(std::span<const int32_t> faces) {
    Edited e;
    for (int32_t face : faces) e.faces.push_back({face, face});
    return e;
}

int32_t copy_out(const std::vector<int32_t>& ids, int32_t* out, int32_t capacity) {
    if (out != nullptr) std::copy_n(ids.begin(), std::min(static_cast<size_t>(std::max(0, capacity)), ids.size()), out);
    return size32(ids.size());
}

int32_t write_matrix(const Matrix& m, float* out) {
    need(out != nullptr, "no matrix");
    std::memcpy(out, m.m, sizeof m.m);
    return m.known;
}

// Insets and extrusions: their quads show what the face shows.
int32_t ringed(med_model& m, const std::vector<Ringed>& rings, med_change* change) {
    Edited edited;
    for (const Ringed& r : rings) {
        if (change == nullptr) break;
        edited.faces.push_back({r.face, r.face});
        for (size_t i = 0; i < r.quads.size(); ++i) {
            m.textures.map_whole(r.quads[i], m.textures.material_of(r.face));
            edited.faces.push_back({r.quads[i], r.face});
            const int32_t outer = m.mesh.loop(*m.mesh.face(r.quads[i]))[0];  // the corner the new vertex came from
            edited.vertices.push_back({r.vertices[i], outer, outer, 0.0f});
        }
    }
    Renumbering to;
    if (!rings.empty()) to = finish(m, change, true, edited);
    m.results.clear();
    for (const Ringed& r : rings) {
        m.results.insert(m.results.end(), {to(r.face), size32(r.quads.size())});
        for (int32_t quad : r.quads) m.results.push_back(to(quad));
        m.results.insert(m.results.end(), r.vertices.begin(), r.vertices.end());
    }
    return size32(rings.size());
}

std::string shading_key(const med_model& m, int32_t part) { return part == -1 ? std::string(Shading::kUnowned) : m.parts.at(part).id; }

// The parts a function was given; none = every one.
std::optional<Shading::Keys> shading_keys(const med_model& m, const int32_t* parts, int32_t count) {
    if (parts == nullptr) return std::nullopt;
    Shading::Keys keys;
    for (int32_t part : given(parts, count)) keys.push_back(shading_key(m, part));
    return keys;
}

std::optional<std::vector<int32_t>> shading_faces(const int32_t* faces, int32_t count) {
    if (faces == nullptr) return std::nullopt;
    const auto ids = given(faces, count);
    return std::vector<int32_t>(ids.begin(), ids.end());
}

template <typename T>
const T* or_null(const std::optional<T>& v) {
    return v ? &*v : nullptr;
}

template <typename F>
int32_t edit_shading(med_model* m, med_change* change, F&& body) {
    return edit_model(m, change, [&](med_change& c) {
        body(m->shaded());
        m->shading_changed(c);
        return MED_OK;
    });
}

// f(loop) for every face id, an empty one where there is no face. Returns the id bound, or MED_NONE without a mesh.
template <typename F>
int32_t each_outline(const med_model& m, F&& f) {
    const auto slots = view<int32_t>(m.derived(), CO_MESH_A_FACE_SLOTS);
    const auto offsets = view<int32_t>(m.derived(), CO_MESH_A_LOOP_OFFSETS);
    const auto loops = view<int32_t>(m.derived(), CO_MESH_A_LOOP_VERTICES);
    for (size_t id = 0; id < slots.size(); ++id) {
        const int32_t slot = slots[id];
        if (slot < 0) {
            f(std::span<const int32_t>());
        } else {
            const auto from = static_cast<size_t>(offsets[static_cast<size_t>(slot)]);
            f(loops.subspan(from, static_cast<size_t>(offsets[static_cast<size_t>(slot) + 1]) - from));
        }
    }
    return loops.empty() ? MED_NONE : size32(slots.size());
}

void append(std::vector<float>& out, V3 p) { out.insert(out.end(), {p.x, p.y, p.z}); }

// The normal a face is laid out by: the largest its corners make with the first.
V3 widest_normal(std::span<const V3> p) {
    V3 best{0, 0, 0};
    float size = 0.0f;
    for (size_t i = 1; i + 1 < p.size(); ++i) {
        for (size_t j = i + 1; j < p.size(); ++j) {
            const V3 n = cenda::model::jcross(p[i] - p[0], p[j] - p[0]);
            if (cenda::model::jlensq(n) > size) {
                best = n;
                size = cenda::model::jlensq(n);
            }
        }
    }
    return best;
}

std::vector<V3> points_of(const float* xyz, int32_t count) {
    std::vector<V3> p;
    for (int32_t i = 0; i < count; ++i) p.push_back(at(xyz, i));
    return p;
}

struct Flat {
    std::vector<float> s, t;
    float lo_s, hi_s, lo_t, hi_t;
};
bool flatten(const float* xyz, int32_t count, Flat& out) {
    const std::vector<V3> p = points_of(xyz, count);
    V3 across, down;
    if (count < 3 || !cenda::model::tangent_frame(widest_normal(p), across, down)) return false;
    out = {};
    out.lo_s = out.lo_t = std::numeric_limits<float>::max();
    out.hi_s = out.hi_t = -out.lo_s;
    for (V3 v : p) {
        const V3 d = v - p[0];
        out.s.push_back(d.x * across.x + d.y * across.y + d.z * across.z);
        out.t.push_back(d.x * down.x + d.y * down.y + d.z * down.z);
        out.lo_s = cenda::model::jmin(out.lo_s, out.s.back());
        out.hi_s = cenda::model::jmax(out.hi_s, out.s.back());
        out.lo_t = cenda::model::jmin(out.lo_t, out.t.back());
        out.hi_t = cenda::model::jmax(out.hi_t, out.t.back());
    }
    return true;
}

}  // namespace

extern "C" {

int32_t med_abi_version(void) { return MED_ABI_VERSION; }
const char* med_last_error(void) { return t_error.c_str(); }

med_model* med_create(int32_t flags) {
    return guarded([&] { return new med_model(flags); });
}
void med_destroy(med_model* m) { delete m; }

int64_t med_results(const med_model* m, const int32_t** out) {
    if (m == nullptr || out == nullptr) return 0;
    *out = m->results.data();
    return static_cast<int64_t>(m->results.size());
}
int64_t med_floats(const med_model* m, const float** out) {
    if (m == nullptr || out == nullptr) return 0;
    *out = m->floats.data();
    return static_cast<int64_t>(m->floats.size());
}

// ---- The mesh -----------------------------------------------------------------------------------------------------------------

int64_t med_array(med_model* m, int32_t which, const void** out) {
    return guarded([&]() -> int64_t {
        need(m != nullptr && out != nullptr, "no model");
        auto give = [&](const auto& v) {
            *out = v.data();
            return static_cast<int64_t>(v.size());
        };
        if (which == MED_POSITIONS) return give(m->mesh.positions());
        if (which == MED_SOUP_OFFSETS || which == MED_SOUP_VERTICES) {
            const Sources& s = m->sources();
            if (s.offsets.empty()) return MED_NONE;
            return which == MED_SOUP_OFFSETS ? give(s.offsets) : give(s.vertices);
        }
        const EditMesh::Arrays& a = m->mesh.arrays();
        switch (which) {
            case MED_FACE_IDS: return give(a.ids);
            case MED_LOOP_OFFSETS: return give(a.offsets);
            case MED_LOOP_VERTICES: return give(*a.loops);
            case MED_LOOP_UVS: return give(*a.uvs);
            case MED_FACE_AUTHORED: return give(a.authored);
            default: throw Refused(MED_ERR_ARG, "no array " + std::to_string(which));
        }
    });
}
int32_t med_face_id_bound(const med_model* m) { return m != nullptr ? m->mesh.face_id_bound() : 0; }

int32_t med_add_vertices(med_model* m, const float* xyz, int32_t count) {
    return edit_model(m, nullptr, [&](med_change&) {
        given(xyz, count);
        const int32_t first = m->mesh.vertex_count();
        for (int32_t i = 0; i < count; ++i) m->mesh.add_vertex(at(xyz, i));
        return first;
    });
}

int32_t med_set_positions(med_model* m, const int32_t* vertices, const float* xyz, int32_t count) {
    return edit_model(m, nullptr, [&](med_change&) {
        const auto ids = given(vertices, count);
        given(xyz, count);
        for (int32_t v : ids) {
            if (!m->mesh.has_vertex(v)) throw Refused(MED_ERR_RANGE, "no vertex " + std::to_string(v));
        }
        for (size_t i = 0; i < ids.size(); ++i) m->mesh.move(ids[i], at(xyz, static_cast<int64_t>(i)));
        return MED_OK;
    });
}

int32_t med_add_face(med_model* m, int32_t face, const int32_t* loop, int32_t count, const float* uvs) {
    return edit_model(m, nullptr, [&](med_change&) { return m->mesh.add_face(face, given(loop, count), uvs); });
}

int32_t med_set_loop(med_model* m, int32_t face, const int32_t* loop, int32_t count, const float* uvs) {
    return edit_model(m, nullptr, [&](med_change&) {
        m->mesh.set_loop(face, given(loop, count), uvs);
        return MED_OK;
    });
}

int32_t med_copy_mesh(med_model* m, const med_model* from) {
    return edit_model(m, nullptr, [&](med_change&) {
        need(from != nullptr, "no model to copy");
        m->copy_mesh(*from);
        return MED_OK;
    });
}

namespace {

med_geometry soup_of(const float* positions, int32_t vertex_count, const float* uvs, int32_t uv_count, const int32_t* indices,
                     int32_t index_count, const int32_t* triangle_faces, int32_t triangle_count) {
    given(positions, vertex_count);
    given(indices, index_count);
    given(triangle_faces, triangle_count);
    need(uv_count == 0 || uvs != nullptr, "no UVs");
    // UVs for only some of the vertices are none.
    const float* used = uv_count >= int64_t{vertex_count} * 2 ? uvs : nullptr;
    return {positions, used, indices, triangle_faces, vertex_count, index_count, triangle_count, 0};
}

}  // namespace

int32_t med_import(med_model* m, const float* positions, int32_t vertex_count, const float* uvs, int32_t uv_count,
                   const int32_t* indices, int32_t index_count, const int32_t* triangle_faces, int32_t triangle_count) {
    return edit_model(m, nullptr, [&](med_change&) {
        m->import(soup_of(positions, vertex_count, uvs, uv_count, indices, index_count, triangle_faces, triangle_count));
        return MED_OK;
    });
}

int32_t med_load(med_model* m, const float* positions, int32_t vertex_count, const float* uvs, int32_t uv_count,
                 const int32_t* indices, int32_t index_count, const int32_t* triangle_faces, int32_t triangle_count,
                 int32_t clear_textures, med_change* change) {
    return edit_model(m, change, [&](med_change& c) {
        const med_geometry soup =
            soup_of(positions, vertex_count, uvs, uv_count, indices, index_count, triangle_faces, triangle_count);
        if (clear_textures != 0) {
            m->textures.clear();
            c.flags |= MED_TEXTURES;
        }
        {
            const Timed timed(c.import_ns);
            m->import(soup);
        }
        m->derive(true, c);
        return MED_OK;
    });
}

int32_t med_same_mesh(med_model* a, med_model* b) {
    return guarded([&]() -> int32_t {
        need(a != nullptr && b != nullptr, "no model");
        return a->mesh.same_as(b->mesh) ? 1 : 0;
    });
}

// ---- Operations -----------------------------------------------------------------------------------------------------------------

int32_t med_subdivide_edge(med_model* m, int32_t a, int32_t b, float t, med_change* change) {
    return edit_model(m, change, [&](med_change&) {
        Subdivided made = subdivide_edge(m->mesh, a, b, t);
        if (made.vertex >= 0) {
            Edited edited = edited_faces(made.faces);
            edited.vertices.push_back({made.vertex, a, b, cenda::model::jclamp(t, 0.001f, 0.999f)});
            const Renumbering to = finish(*m, change, false, edited);
            for (int32_t& face : made.faces) face = to(face);
        }
        m->results = std::move(made.faces);
        return made.vertex;
    });
}

int32_t med_subdivide_edge_at(med_model* m, const float point[3], const float e1[3], const float e2[3], med_change* change) {
    int32_t a = MED_NONE, b = MED_NONE;
    float t = 0.5f;
    const int32_t found = guarded([&]() -> int32_t {
        need(m != nullptr && point != nullptr && e1 != nullptr && e2 != nullptr, "no point");
        if (change != nullptr) *change = {};
        a = vertex_near(m->mesh, at(e1, 0));
        b = vertex_near(m->mesh, at(e2, 0));
        if (a < 0 || b < 0 || a == b) return MED_NONE;
        const V3 from = m->mesh.position(a), along = m->mesh.position(b) - from;
        const float length_sq = cenda::model::jlensq(along);
        if (length_sq > cenda::model::kPositionEpsilon * cenda::model::kPositionEpsilon) {
            t = cenda::model::jdot(at(point, 0) - from, along) / length_sq;
        }
        return MED_OK;
    });
    return found == MED_OK ? med_subdivide_edge(m, a, b, t, change) : found;
}

int32_t med_split_faces(med_model* m, int32_t a, int32_t b, med_change* change) {
    return edit_model(m, change, [&](med_change&) {
        const std::vector<Split> splits = split_faces(m->mesh, a, b);
        Edited edited;
        for (const Split& s : splits) {
            if (change != nullptr) m->textures.split(s.face, s.face, s.made, s.t, s.along_u);
            edited.faces.push_back({s.face, s.face});
            edited.faces.push_back({s.made, s.face});
        }
        Renumbering to;
        if (!splits.empty()) to = finish(*m, change, true, edited);
        m->results.clear();
        for (const Split& s : splits) {
            m->results.insert(m->results.end(), {to(s.face), to(s.made), std::bit_cast<int32_t>(s.t), s.along_u ? 1 : 0});
        }
        return size32(splits.size());
    });
}

int32_t med_delete_face(med_model* m, int32_t face, med_change* change) {
    return edit_model(m, change, [&](med_change&) -> int32_t {
        if (!m->mesh.remove_face(face)) return MED_NONE;
        finish(*m, change, change != nullptr && m->textures.unmap(face), edited_faces({&face, 1}));
        return MED_OK;
    });
}

int32_t med_create_face(med_model* m, const int32_t* vertices, int32_t count, int32_t material, med_change* change) {
    return edit_model(m, change, [&](med_change&) -> int32_t {
        const auto loop = given(vertices, count);
        if (!m->mesh.objection(loop).empty()) return MED_NONE;
        const int32_t face = m->mesh.add_face(-1, loop, nullptr);
        if (change != nullptr) m->textures.map_whole(face, material);
        return finish(*m, change, true, {{{face, -1}}, {}})(face);
    });
}

int32_t med_merge_vertices(med_model* m, int32_t keep, const int32_t* vertices, int32_t count, med_change* change) {
    return edit_model(m, change, [&](med_change&) {
        const Merged merged = merge_vertices(m->mesh, keep, given(vertices, count));
        if (change != nullptr) {
            for (int32_t face : merged.dropped) m->textures.unmap(face);
        }
        // Nobody else's id changes: no face is made.
        std::vector<int32_t> touched = merged.rewritten;
        touched.insert(touched.end(), merged.dropped.begin(), merged.dropped.end());
        if (merged.count > 0) finish(*m, change, !merged.dropped.empty(), edited_faces(touched));
        m->results.assign(1, size32(merged.rewritten.size()));
        m->results.insert(m->results.end(), touched.begin(), touched.end());
        return merged.count;
    });
}

int32_t med_merge_coincident(med_model* m, const int32_t* vertices, int32_t count, med_change* change) {
    return edit_model(m, change, [&](med_change&) { return m->merge_coincident(given(vertices, count), change); });
}

int32_t med_scale_faces(med_model* m, const int32_t* faces, int32_t count, float factor, const float* pivot, med_change* change) {
    return edit_model(m, change, [&](med_change&) {
        m->results = scale_faces(m->mesh, given(faces, count), factor, pivot);
        if (!m->results.empty() && change != nullptr) {
            m->take_back(m->results);
            m->follow(m->results, *change);
        }
        return size32(m->results.size());
    });
}

int32_t med_inset_faces(med_model* m, const int32_t* faces, int32_t count, float amount, med_change* change) {
    return edit_model(m, change, [&](med_change&) { return ringed(*m, inset_faces(m->mesh, given(faces, count), amount), change); });
}

int32_t med_extrude_faces(med_model* m, const int32_t* faces, int32_t count, float offset, med_change* change) {
    return edit_model(m, change,
                      [&](med_change&) { return ringed(*m, extrude_faces(m->mesh, given(faces, count), offset), change); });
}

int32_t med_move_vertices(med_model* m, const int32_t* vertices, const float* xyz, int32_t count, med_change* change) {
    return edit_model(m, change, [&](med_change& c) {
        given(xyz, count);
        m->move(given(vertices, count), xyz, c);
        return MED_OK;
    });
}

int32_t med_commit(med_model* m, med_change* change) {
    return edit_model(m, change, [&](med_change& c) {
        m->commit(c);
        return MED_OK;
    });
}

int32_t med_move_corners(med_model* m, const float* xyz, int32_t count, med_change* change) {
    return edit_model(m, change, [&](med_change& c) {
        given(xyz, count);
        m->move_corners(xyz, count, c);
        return MED_OK;
    });
}

int32_t med_derive(med_model* m, med_change* change) {
    return edit_model(m, change, [&](med_change& c) {
        m->derive(true, c);
        return MED_OK;
    });
}

void med_defer_begin(med_model* m) {
    if (m != nullptr) m->defer();
}

int32_t med_defer_end(med_model* m, med_change* change) {
    return edit_model(m, change, [&](med_change& c) {
        m->undefer(c);
        return MED_OK;
    });
}

// ---- The derived mesh ------------------------------------------------------------------------------------------------------------

co_mesh* med_derived(med_model* m) { return m != nullptr ? m->share_derived() : nullptr; }
int32_t med_is_live(const med_model* m) { return m != nullptr && m->live() ? 1 : 0; }

co_mesh* med_derive_with(med_model* m, const med_model* textures, int32_t stages) {
    return guarded([&] {
        need(m != nullptr, "no model");
        return m->derive_with(textures != nullptr ? &textures->textures : nullptr, stages).release();
    });
}

int32_t med_bounds(const med_model* m, float out[6]) {
    return guarded([&]() -> int32_t {
        need(m != nullptr && out != nullptr, "no model");
        const auto loops = view<int32_t>(m->derived(), CO_MESH_A_LOOP_VERTICES);
        if (loops.empty()) return MED_NONE;
        put(out, 0, m->mesh.position(loops[0]));
        put(out, 1, m->mesh.position(loops[0]));
        for (int32_t v : loops) {
            const float* p = &m->mesh.positions()[static_cast<size_t>(v) * 3];
            for (int k = 0; k < 3; ++k) {
                if (p[k] < out[k]) out[k] = p[k];
                if (p[k] > out[3 + k]) out[3 + k] = p[k];
            }
        }
        return MED_OK;
    });
}

int32_t med_face_outlines(med_model* m) {
    return edit_model(m, nullptr, [&](med_change&) {
        m->floats.clear();
        m->results.clear();
        std::vector<int32_t> counts;
        const int32_t bound = each_outline(*m, [&](std::span<const int32_t> loop) {
            m->results.push_back(size32(m->floats.size()));
            counts.push_back(size32(loop.size()));
            for (int32_t v : loop) append(m->floats, m->mesh.position(v));
        });
        m->results.push_back(size32(m->floats.size()));
        m->results.insert(m->results.end(), counts.begin(), counts.end());
        return bound;
    });
}

int32_t med_edge_segments(med_model* m) {
    return edit_model(m, nullptr, [&](med_change&) {
        m->floats.clear();
        each_outline(*m, [&](std::span<const int32_t> loop) {
            for (size_t i = 0; i < loop.size(); ++i) {
                append(m->floats, m->mesh.position(loop[i]));
                append(m->floats, m->mesh.position(loop[(i + 1) % loop.size()]));
            }
        });
        return size32(m->floats.size() / 6);
    });
}

int32_t med_face_in_region(med_model* m, int32_t face) {
    return edit_model(m, nullptr, [&](med_change&) -> int32_t {
        m->floats.clear();
        const Mapping* mapping = m->textures.mappings().find(face);
        const auto slots = view<int32_t>(m->derived(), CO_MESH_A_FACE_SLOTS);
        if (mapping == nullptr || face < 0 || face >= size32(slots.size()) || slots[static_cast<size_t>(face)] < 0) return MED_NONE;
        const co_face_mapping& r = mapping->map;
        const float w = r.u1 - r.u0, h = r.v1 - r.v0;
        if (w < 1e-6f || h < 1e-6f) return MED_NONE;
        const auto uvs = view<float>(m->derived(), CO_MESH_A_CORNER_UVS);
        const auto offsets = view<int32_t>(m->derived(), CO_MESH_A_LOOP_OFFSETS);
        const auto slot = static_cast<size_t>(slots[static_cast<size_t>(face)]);
        const auto from = static_cast<size_t>(offsets[slot]), end = static_cast<size_t>(offsets[slot + 1]);
        for (size_t c = from; c < end; ++c) m->floats.push_back(cenda::model::jclamp((uvs[c * 2] - r.u0) / w, 0.0f, 1.0f));
        for (size_t c = from; c < end; ++c) m->floats.push_back(cenda::model::jclamp((uvs[c * 2 + 1] - r.v0) / h, 0.0f, 1.0f));
        return size32(end - from);
    });
}

int32_t med_triangle_textures(med_model* m) {
    return edit_model(m, nullptr, [&](med_change&) {
        bool any = false;  // a face with a material of its own
        m->textures.mappings().each([&](int32_t, const Mapping& mapping) { any |= mapping.map.material_id != Textures::kDefault; });
        m->results.clear();
        for (int32_t face : view<int32_t>(m->derived(), CO_MESH_A_TRI_FACE_IDS)) {
            const Mapping* mapping = any ? m->textures.mappings().find(face) : nullptr;
            const Material* material = mapping != nullptr ? m->textures.materials().find(mapping->map.material_id) : nullptr;
            m->results.push_back(material != nullptr ? material->texture : 0);
        }
        return size32(m->results.size());
    });
}

int32_t med_corner_sources(med_model* m) {
    return edit_model(m, nullptr, [&](med_change&) {
        m->results.clear();
        const auto slots = view<int32_t>(m->derived(), CO_MESH_A_CORNER_FACES);
        const auto ids = view<int32_t>(m->derived(), CO_MESH_A_FACE_IDS);
        std::vector<const Range*> parts;
        for (const Part& p : m->parts.all()) {
            if (p.range && p.range->vertex_count > 0) parts.push_back(&*p.range);
        }
        std::ranges::stable_sort(parts, {}, &Range::face_start);
        for (size_t c = 0; c < slots.size(); ++c) {
            const auto sources = m->sources_at(size32(c));
            int32_t pick = sources.empty() ? -1 : sources[0];
            // Where parts touch, one vertex came from several: the one of the part the face is in.
            if (sources.size() > 1) {
                const int32_t face = ids[static_cast<size_t>(slots[c])];
                const auto after = std::ranges::upper_bound(parts, face, {}, &Range::face_start);
                if (after != parts.begin()) {
                    const auto own = std::ranges::find_if(sources, [&](int32_t s) { return (*(after - 1))->has_vertex(s); });
                    if (own != sources.end()) pick = *own;
                }
            }
            m->results.push_back(pick);
        }
        return size32(m->results.size());
    });
}

// ---- Topology ------------------------------------------------------------------------------------------------------------------------

int32_t med_edge_loop(const co_mesh* mesh, int32_t edge, int32_t* out, int32_t capacity) {
    return guarded([&] { return copy_out(edge_loop(mesh, edge), out, capacity); });
}
int32_t med_edge_ring(const co_mesh* mesh, int32_t edge, int32_t* out, int32_t capacity) {
    return guarded([&] { return copy_out(edge_ring(mesh, edge), out, capacity); });
}
int32_t med_face_loop(const co_mesh* mesh, int32_t face, int32_t edge, int32_t* out, int32_t capacity) {
    return guarded([&] { return copy_out(face_loop(mesh, face, edge), out, capacity); });
}
int32_t med_vertex_ring(const co_mesh* mesh, int32_t vertex, int32_t* out, int32_t capacity) {
    return guarded([&] { return copy_out(vertex_ring(mesh, vertex), out, capacity); });
}
int32_t med_border_chain(const co_mesh* mesh, int32_t vertex, int32_t* out, int32_t capacity) {
    return guarded([&] { return copy_out(border_chain(mesh, vertex), out, capacity); });
}
int32_t med_face_islands(const co_mesh* mesh, int32_t* out, int32_t capacity) {
    return guarded([&] {
        std::vector<int32_t> island;
        const int32_t count = face_islands(mesh, island);
        copy_out(island, out, capacity);
        return count;
    });
}
float med_face_bend(const co_mesh* mesh, int32_t face) { return face_bend(mesh, face); }

// ---- Textures ------------------------------------------------------------------------------------------------------------------------

int32_t med_map_faces(med_model* m, const co_face_mapping* mappings, const int32_t* flags, int32_t count) {
    return edit_model(m, nullptr, [&](med_change&) {
        const auto maps = given(mappings, count);
        for (size_t i = 0; i < maps.size(); ++i) {
            m->textures.map({maps[i], flags != nullptr && (flags[i] & CO_MESH_MAPPING_AUTHORED_UVS) != 0});
        }
        return MED_OK;
    });
}

int32_t med_unmap_face(med_model* m, int32_t face) {
    return edit_model(m, nullptr, [&](med_change&) -> int32_t { return m->textures.unmap(face) ? MED_OK : MED_NONE; });
}

int32_t med_map_whole(med_model* m, const int32_t* faces, const int32_t* materials, int32_t count) {
    return edit_model(m, nullptr, [&](med_change&) {
        const auto ids = given(faces, count);
        const auto shown = given(materials, count);
        int32_t unknown = 0;
        for (size_t i = 0; i < ids.size(); ++i) unknown += m->textures.map_whole(ids[i], shown[i]) ? 0 : 1;
        return unknown;
    });
}

int32_t med_split_mapping(med_model* m, int32_t face, int32_t first, int32_t second, float t, int32_t along_u) {
    return edit_model(m, nullptr, [&](med_change&) {
        m->textures.split(face, first, second, t, along_u != 0);
        return MED_OK;
    });
}

int32_t med_renumber_mappings(med_model* m, const int32_t* pairs, int32_t count) {
    return edit_model(m, nullptr, [&](med_change&) {
        const auto ids = given(pairs, int64_t{count} * 2);
        std::vector<Textures::Renumbered> faces;
        for (size_t i = 0; i < ids.size(); i += 2) faces.push_back({ids[i], ids[i + 1]});
        m->textures.renumber(faces);
        return MED_OK;
    });
}

int32_t med_mappings(const med_model* m, co_face_mapping* out, int32_t* flags, int32_t capacity) {
    if (m == nullptr) return MED_ERR_ARG;
    int32_t i = 0;
    m->textures.mappings().each([&](int32_t, const Mapping& mapping) {
        if (i < capacity && out != nullptr) out[i] = mapping.map;
        if (i < capacity && flags != nullptr) flags[i] = mapping.authored ? CO_MESH_MAPPING_AUTHORED_UVS : 0;
        ++i;
    });
    return i;
}

int32_t med_set_material(med_model* m, const med_material* material) {
    return edit_model(m, nullptr, [&](med_change&) {
        need(material != nullptr && material->name != nullptr && material->id >= 0, "a material needs an id and a name");
        Material made{material->id, material->texture, material->layer, material->emissive != 0, material->tint, {}, material->name};
        if (material->has_base != 0) made.base = std::to_array(material->base);
        m->textures.set(std::move(made));
        return MED_OK;
    });
}

int32_t med_remove_material(med_model* m, int32_t id) {
    return edit_model(m, nullptr, [&](med_change&) -> int32_t { return m->textures.remove(id) ? MED_OK : MED_NONE; });
}

int32_t med_material_count(const med_model* m) { return m != nullptr ? size32(m->textures.materials().size()) : 0; }

int32_t med_material_at(const med_model* m, int32_t index, med_material* out) {
    if (m == nullptr || out == nullptr) return MED_ERR_ARG;
    int32_t i = 0;
    m->textures.materials().each([&](int32_t, const Material& material) {
        if (i++ != index) return;
        *out = {material.id, material.texture, material.layer, material.emissive ? 1 : 0, material.tint, material.base ? 1 : 0,
                {}, material.name.c_str()};
        if (material.base) std::ranges::copy(*material.base, out->base);
    });
    return index >= 0 && index < i ? MED_OK : MED_ERR_RANGE;
}

void med_clear_textures(med_model* m) {
    if (m != nullptr) m->textures.clear();
}

int32_t med_adopt_authored_uvs(med_model* m, float tolerance) {
    return edit_model(m, nullptr, [&](med_change&) { return m->adopt_authored_uvs(tolerance); });
}

int32_t med_pack_uvs(med_model* m, float out_stats[2]) {
    return edit_model(m, nullptr, [&](med_change&) {
        const Textures::Packed packed = m->textures.pack(m->derived());
        if (out_stats != nullptr) {
            out_stats[0] = static_cast<float>(packed.shelves);
            out_stats[1] = packed.used;
        }
        return packed.faces;
    });
}

int32_t med_polygon_normal(const float* xyz, int32_t count, float out[3]) {
    return guarded([&]() -> int32_t {
        need(xyz != nullptr && out != nullptr, "no polygon");
        put(out, 0, widest_normal(points_of(xyz, count)));
        return MED_OK;
    });
}

int32_t med_flatten_polygon(const float* xyz, int32_t count, float* out) {
    return guarded([&]() -> int32_t {
        need(xyz != nullptr && out != nullptr, "no polygon");
        Flat f;
        if (!flatten(xyz, count, f)) return MED_NONE;
        const float w = f.hi_s - f.lo_s, h = f.hi_t - f.lo_t;
        if (w < cenda::model::kPositionEpsilon || h < cenda::model::kPositionEpsilon) return MED_NONE;
        for (int32_t i = 0; i < count; ++i) {
            out[i] = (f.s[static_cast<size_t>(i)] - f.lo_s) / w;
            out[count + i] = 1.0f - (f.t[static_cast<size_t>(i)] - f.lo_t) / h;
        }
        return MED_OK;
    });
}

int32_t med_polygon_size(const float* xyz, int32_t count, float out[2]) {
    return guarded([&]() -> int32_t {
        need(xyz != nullptr && out != nullptr, "no polygon");
        Flat f;
        if (!flatten(xyz, count, f)) return MED_NONE;
        out[0] = f.hi_s - f.lo_s;
        out[1] = f.hi_t - f.lo_t;
        return MED_OK;
    });
}

// ---- Parts ------------------------------------------------------------------------------------------------------------------------------

void med_set_parents(med_model* m, med_parent_fn parents, void* user) {
    if (m != nullptr) m->parts.set_parents(parents, user);
}

int32_t med_part_count(const med_model* m) { return m != nullptr ? m->parts.count() : 0; }

int32_t med_part_at(const med_model* m, int32_t part, med_part* out) {
    return guarded([&]() -> int32_t {
        need(m != nullptr && out != nullptr, "no model");
        const Part& p = m->parts.at(part);
        auto text = [](const std::optional<std::string>& s) { return s ? s->c_str() : nullptr; };
        const Range r = p.range.value_or(Range{});
        *out = {p.id.c_str(), text(p.name), text(p.parent), text(p.bone), {}, {}, {}, {}, p.visible ? 1 : 0, p.locked ? 1 : 0,
                p.range ? 1 : 0, r.vertex_start, r.vertex_count, r.index_start, r.index_count, r.face_start, r.face_count, p.revision};
        put(out->origin, 0, p.placement.origin);
        put(out->position, 0, p.placement.position);
        put(out->rotation, 0, p.placement.rotation);
        put(out->scale, 0, p.placement.scale);
        return MED_OK;
    });
}

int32_t med_part_geometry(const med_model* m, int32_t part, med_geometry* out) {
    return guarded([&]() -> int32_t {
        need(m != nullptr && out != nullptr, "no model");
        *out = m->parts.at(part).geometry->view();
        return MED_OK;
    });
}

namespace {

const char* shown_name(const char* name) { return name != nullptr ? name : "null"; }

}  // namespace

int32_t med_part_add(med_model* m, const med_part* part, const med_geometry* geometry, med_change* change) {
    return edit_model(m, change, [&](med_change& c) {
        need(part != nullptr && geometry != nullptr, "no part");
        const int32_t made = m->parts.add(*part, Geometry::of(*geometry, shown_name(part->name)));
        m->bake(c);
        return made;
    });
}

int32_t med_part_duplicate(med_model* m, int32_t part, const char* new_id, med_change* change) {
    return edit_model(m, change, [&](med_change& c) {
        need(new_id != nullptr, "no id");
        const int32_t made = m->parts.duplicate(part, new_id);
        m->bake(c);
        return made;
    });
}

int32_t med_parts_merge(med_model* m, const int32_t* parts, int32_t count, const char* new_id, const char* name, med_change* change) {
    return edit_model(m, change, [&](med_change& c) {
        const auto ids = given(parts, count);
        need(ids.size() >= 2 && new_id != nullptr, "merging takes two parts and an id");
        for (int32_t part : ids) m->parts.at(part);
        const int32_t made = m->parts.merge(ids, new_id, name != nullptr ? name : "");
        m->bake(c);
        return made;
    });
}

int32_t med_parts_replace(med_model* m, const med_part* parts, const med_geometry* geometry, int32_t count, med_change* change) {
    return edit_model(m, change, [&](med_change& c) {
        m->parts.replace(given(parts, count), given(geometry, count));
        m->bake(c);
        return MED_OK;
    });
}

int32_t med_part_remove(med_model* m, int32_t part, med_change* change) {
    return edit_model(m, change, [&](med_change& c) {
        m->parts.remove(part);
        m->bake(c);
        return MED_OK;
    });
}

int32_t med_part_rename(med_model* m, int32_t part, const char* name) {
    return edit_model(m, nullptr, [&](med_change&) {
        m->parts.rename(part, name);
        return MED_OK;
    });
}

int32_t med_part_lock(med_model* m, int32_t part, int32_t locked) {
    return edit_model(m, nullptr, [&](med_change&) {
        m->parts.lock(part, locked != 0);
        return MED_OK;
    });
}

int32_t med_part_show(med_model* m, int32_t part, int32_t visible, med_change* change) {
    return edit_model(m, change, [&](med_change& c) -> int32_t {
        if (!m->parts.show(part, visible != 0)) return MED_NONE;
        m->bake(c);
        return MED_OK;
    });
}

int32_t med_part_attach(med_model* m, int32_t part, const char* parent, med_change* change) {
    return edit_model(m, change, [&](med_change& c) -> int32_t {
        if (!m->parts.attach(part, parent)) return MED_NONE;
        m->bake(c);
        return MED_OK;
    });
}

namespace {

// Something moved: bake, or note it while a hold is open.
void moved(med_model& m, med_change& c) {
    if (m.parts.holds > 0) {
        m.parts.pending = true;
    } else {
        m.bake(c);
    }
}

}  // namespace

int32_t med_parts_transform(med_model* m, const int32_t* parts, const float* transforms, int32_t count, med_change* change) {
    return edit_model(m, change, [&](med_change& c) {
        const auto ids = given(parts, count);
        given(transforms, count);
        for (int32_t part : ids) m->parts.at(part);
        m->results.clear();
        for (size_t i = 0; i < ids.size(); ++i) {
            if (m->parts.place(ids[i], Placement::of(transforms + i * 12))) m->results.push_back(ids[i]);
        }
        const std::vector<int32_t> placed = m->results;  // a bake has results of its own
        if (!placed.empty()) moved(*m, c);
        m->results = placed;
        return size32(placed.size());
    });
}

int32_t med_part_set_geometry(med_model* m, int32_t part, const med_geometry* geometry, med_change* change) {
    return edit_model(m, change, [&](med_change& c) -> int32_t {
        need(geometry != nullptr, "no geometry");
        const Part& p = m->parts.at(part);
        if (!m->parts.set_geometry(part, Geometry::of(*geometry, p.name.value_or("null")))) return MED_NONE;
        m->bake(c);
        return MED_OK;
    });
}

int32_t med_part_move_vertex(med_model* m, int32_t part, int32_t vertex, const float xyz[3], med_change* change) {
    return edit_model(m, change, [&](med_change& c) {
        need(xyz != nullptr, "no position");
        const int32_t count = m->parts.move_vertex(part, vertex, at(xyz, 0));
        if (count > 0) m->bake(c);
        return count;
    });
}

int32_t med_parts_take_corners(med_model* m, const int32_t* corners, const float* xyz, int32_t count) {
    return edit_model(m, nullptr, [&](med_change&) {
        const auto ids = given(corners, count);
        given(xyz, count);
        std::vector<Parts::Moved> moved;
        for (size_t i = 0; i < ids.size(); ++i) {
            // Without a mesh the numbers are the baked vertices' own.
            const auto from = m->derived() != nullptr ? m->sources_at(ids[i]) : std::span<const int32_t>(&ids[i], 1);
            moved.push_back({from, at(xyz, static_cast<int64_t>(i))});
        }
        m->parts.take(moved);
        return MED_OK;
    });
}

int32_t med_parts_take_vertices(med_model* m, const int32_t* vertices, int32_t count) {
    return edit_model(m, nullptr, [&](med_change&) {
        m->take_back(given(vertices, count));
        return MED_OK;
    });
}

int32_t med_part_grown(const med_model* m, int32_t part, const med_grown** out) {
    return guarded([&]() -> int32_t {
        need(m != nullptr && out != nullptr, "no model");
        const auto& grown = m->parts.at(part).geometry->grown;
        *out = reinterpret_cast<const med_grown*>(grown.data());
        return size32(grown.size());
    });
}

int32_t med_part_world(med_model* m, int32_t part, float out[16]) {
    // Not guarded(): the host's parents function calls back into here, and the outer call keeps its error.
    try {
        need(m != nullptr, "no model");
        return write_matrix(m->parts.world(part), out);
    } catch (const std::exception&) {
        return MED_ERR_RANGE;
    }
}

int32_t med_part_baked(const med_model* m, int32_t part, float out[16]) {
    return guarded([&]() -> int32_t {
        need(m != nullptr, "no model");
        const auto& baked = m->parts.at(part).baked;
        return baked ? write_matrix(*baked, out) : MED_NONE;
    });
}

void med_parts_hold(med_model* m) {
    if (m != nullptr) ++m->parts.holds;
}

int32_t med_parts_release(med_model* m, med_change* change) {
    return edit_model(m, change, [&](med_change& c) {
        if (m->parts.holds == 0 || --m->parts.holds > 0 || !m->parts.pending) return 0;
        m->bake(c);
        return 1;
    });
}

void med_parts_state(const med_model* m, int32_t* holds, int32_t* pending, int64_t* bakes) {
    if (m == nullptr) return;
    if (holds != nullptr) *holds = m->parts.holds;
    if (pending != nullptr) *pending = m->parts.pending ? 1 : 0;
    if (bakes != nullptr) *bakes = m->parts.bakes();
}

int32_t med_parents_moved(med_model* m, int32_t flags, med_change* change) {
    return edit_model(m, change, [&](med_change& c) {
        m->parts.forget_worlds();
        if ((flags & MED_POSED) == 0) moved(*m, c);
        return MED_OK;
    });
}

int32_t med_parts_bake(med_model* m, med_change* change) {
    return edit_model(m, change, [&](med_change& c) {
        m->bake(c);
        return MED_OK;
    });
}

int32_t med_parts_bake_if_moved(med_model* m, med_change* change) {
    return edit_model(m, change, [&](med_change& c) {
        if (!m->parts.moved_since_bake()) return 0;
        m->bake(c);
        return 1;
    });
}

int32_t med_baked(med_model* m, med_geometry* out) {
    return edit_model(m, nullptr, [&](med_change&) {
        need(out != nullptr, "no geometry");
        const Parts::Bake& bake = m->parts.last_bake();
        *out = bake.mesh.view();
        m->results.clear();
        for (const Textures::Renumbered& r : bake.faces) m->results.insert(m->results.end(), {r.from, r.to});
        return size32(bake.faces.size());
    });
}

// ---- Shading ----------------------------------------------------------------------------------------------------------------------------

int32_t med_shade_faces(med_model* m, const int32_t* faces, int32_t count, int32_t smooth, med_change* change) {
    return edit_shading(m, change, [&](const Shading::View& v) { m->shading.set_smooth(v, given(faces, count), smooth != 0); });
}

int32_t med_shade_parts(med_model* m, const int32_t* parts, int32_t count, int32_t smooth, med_change* change) {
    return edit_shading(m, change, [&](const Shading::View& v) {
        const auto keys = shading_keys(*m, parts, count);
        m->shading.set_smooth(v, Shading::faces_of(v, or_null(keys)), smooth != 0);
    });
}

int32_t med_shade_auto(med_model* m, const int32_t* parts, int32_t part_count, const int32_t* faces, int32_t face_count, float degrees,
                       med_change* change) {
    return edit_shading(m, change, [&](const Shading::View& v) {
        const auto keys = shading_keys(*m, parts, part_count);
        const auto ids = shading_faces(faces, face_count);
        m->shading.set_auto_smooth(v, or_null(keys), or_null(ids), degrees);
    });
}

int32_t med_mark_sharp(med_model* m, const int32_t* parts, int32_t part_count, const float* edges, int32_t edge_count, int32_t sharp,
                       med_change* change) {
    return edit_shading(m, change, [&](const Shading::View& v) {
        const auto keys = shading_keys(*m, parts, part_count);
        m->shading.mark_sharp(v, or_null(keys), given(edges, int64_t{edge_count} * 6), sharp != 0);
    });
}

int32_t med_clear_sharp(med_model* m, const int32_t* parts, int32_t part_count, med_change* change) {
    return edit_shading(m, change, [&](const Shading::View&) {
        const auto keys = shading_keys(*m, parts, part_count);
        m->shading.clear_sharp(or_null(keys));
    });
}

int32_t med_clear_custom_normals(med_model* m, const int32_t* parts, int32_t part_count, const int32_t* faces, int32_t face_count,
                                 med_change* change) {
    return edit_shading(m, change, [&](const Shading::View& v) {
        const auto keys = shading_keys(*m, parts, part_count);
        const auto ids = shading_faces(faces, face_count);
        m->shading.clear_custom_normals(v, or_null(keys), or_null(ids));
    });
}

int32_t med_clear_shading(med_model* m, med_change* change) {
    return edit_shading(m, change, [&](const Shading::View&) { m->shading.clear(); });
}

int32_t med_corner_normals(med_model* m, const int16_t** out, int32_t changed[2]) {
    return edit_model(m, nullptr, [&](med_change&) -> int32_t {
        need(out != nullptr, "no result");
        int32_t span[2];
        const std::vector<int16_t>* normals = m->corner_normals(span);
        if (changed != nullptr) std::copy_n(span, 2, changed);
        if (normals == nullptr) return MED_NONE;
        *out = normals->data();
        return size32(normals->size() / 2);
    });
}

int32_t med_shading_summary(med_model* m, med_shading_info* out, int32_t capacity) {
    return edit_model(m, nullptr, [&](med_change&) {
        m->shadings = m->shading.summary(m->shaded());
        for (size_t i = 0; out != nullptr && i < m->shadings.size() && size32(i) < capacity; ++i) {
            const Shading::Summary& s = m->shadings[i];
            const auto part = std::ranges::find(m->parts.all(), s.key, &Part::id);
            const int32_t place = s.key.empty() ? -1 : part == m->parts.all().end() ? -2 : size32(static_cast<size_t>(part - m->parts.all().begin()));
            out[i] = {place, s.faces, s.smooth, s.sharp_edges, s.custom_normals, s.auto_smooth, s.key.c_str()};
        }
        return size32(m->shadings.size());
    });
}

const co_shading* med_part_shading(const med_model* m, int32_t part) {
    return guarded([&] {
        need(m != nullptr, "no model");
        return m->shading.store(shading_key(*m, part));
    });
}

int32_t med_shading_load(med_model* m, const co_doc* doc, int32_t fallback, med_change* change) {
    return edit_shading(m, change, [&](const Shading::View& v) {
        need(doc != nullptr, "no document");
        m->shading.load(doc, shading_key(*m, fallback), v);
    });
}

int32_t med_shading_save(med_model* m, co_doc* doc) {
    return edit_model(m, nullptr, [&](med_change&) {
        need(doc != nullptr, "no document");
        m->shading.save(doc, m->shaded());
        return MED_OK;
    });
}

// ---- Palette -----------------------------------------------------------------------------------------------------------------------------

int32_t med_palette_bind(med_model* m, const med_part_skin* skins, int32_t count, med_binding* out) {
    return edit_model(m, nullptr, [&](med_change&) {
        need(out != nullptr, "no binding");
        m->palette.bind(m->derived(), m->sources().offsets, m->sources().vertices, m->parts, given(skins, skins != nullptr ? count : 0));
        *out = m->palette.view();
        return MED_OK;
    });
}

int32_t med_palette_fill(med_model* m, const float base[16], int32_t base_properties, const med_pose* pose, float* out,
                         int32_t capacity) {
    return edit_model(m, nullptr, [&](med_change&) {
        need(base != nullptr && out != nullptr, "no palette");
        return m->palette.fill(m->parts, Matrix::of(base, base_properties), pose, out, capacity);
    });
}

// ---- Snapshots -----------------------------------------------------------------------------------------------------------------------------

med_snapshot* med_capture(med_model* m) {
    return guarded([&] {
        need(m != nullptr, "no model");
        return new med_snapshot{m->capture()};
    });
}
void med_snapshot_destroy(med_snapshot* s) { delete s; }

int32_t med_restore(med_model* m, const med_snapshot* s, const med_snapshot* since, med_change* change) {
    return edit_model(m, change, [&](med_change& c) {
        need(s != nullptr, "no snapshot");
        m->restore(*s, since, c);
        return MED_OK;
    });
}

int32_t med_same_snapshot(const med_snapshot* a, const med_snapshot* b) {
    return guarded([&]() -> int32_t {
        need(a != nullptr && b != nullptr, "no snapshot");
        return a->mesh.same_as(b->mesh) && a->textures.same_as(b->textures) && a->sources == b->sources &&
                       a->parts.same_as(b->parts) && a->shading.same_as(b->shading)
                   ? 1
                   : 0;
    });
}

// ---- Shapes, winding -----------------------------------------------------------------------------------------------------------------------

int32_t med_shape(int32_t kind, const float size[3], med_geometry* out) {
    return guarded([&]() -> int32_t {
        need(size != nullptr && out != nullptr, "no size");
        *out = shape(kind, size);
        return MED_OK;
    });
}

int32_t med_analyze_winding(med_model* m, med_winding* out) {
    return edit_model(m, nullptr, [&](med_change&) {
        need(out != nullptr, "no result");
        *out = analyze_winding(m->mesh, m->winding);
        return MED_OK;
    });
}

}  // extern "C"
