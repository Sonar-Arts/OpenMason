#include "model.hpp"

#include "point_grid.hpp"

#include <algorithm>
#include <map>
#include <numeric>

namespace mason::edit {

namespace {

void check(int32_t result) {
    if (result >= 0) return;
    throw Refused(result == CO_ERR_RANGE ? MED_ERR_RANGE : MED_ERR_ARG, co_last_error());
}

Derived new_mesh() {
    Derived mesh(co_mesh_create());
    if (mesh == nullptr) throw std::bad_alloc();
    return mesh;
}

bool same_triangles(const co_mesh* a, const co_mesh* b) {
    auto same = [&](int32_t which) { return std::ranges::equal(view<int32_t>(a, which), view<int32_t>(b, which)); };
    return a != nullptr && same(CO_MESH_A_TRI_INDICES) && same(CO_MESH_A_TRI_FACE_IDS);
}

}  // namespace

std::span<const int32_t> Sources::of(int32_t vertex) const {
    if (vertex < 0 || static_cast<size_t>(vertex) + 1 >= offsets.size()) return {};
    const auto from = static_cast<size_t>(offsets[static_cast<size_t>(vertex)]);
    return {vertices.data() + from, static_cast<size_t>(offsets[static_cast<size_t>(vertex) + 1]) - from};
}

std::span<const int32_t> Model::sources_at(int32_t corner) const {
    const auto loops = view<int32_t>(derived(), CO_MESH_A_LOOP_VERTICES);
    if (corner < 0 || corner >= size32(loops.size())) return {};
    return sources_.of(loops[static_cast<size_t>(corner)]);
}

// ---- Getting a mesh -----------------------------------------------------------------------------------------------------

void Model::copy_mesh(const Model& from) {
    mesh = EditMesh(from.mesh);
    sources_ = {};
    forget_derived();
}

void Model::import(const med_geometry& soup) {
    Derived fresh = new_mesh();
    const bool uvs = soup.uvs != nullptr;
    check(co_mesh_import(fresh.get(), soup.positions, soup.vertex_count, soup.uvs, uvs ? int64_t{soup.vertex_count} * 2 : 0,
                         soup.indices, soup.index_count, soup.triangle_faces,
                         soup.triangle_faces != nullptr ? soup.triangle_count : 0, cenda::model::kPositionEpsilon, 0));
    mesh.take(fresh.get());
    forget_derived();
    const auto offsets = view<int32_t>(fresh.get(), CO_MESH_A_VERTEX_SOUP_OFFSETS);
    const auto vertices = view<int32_t>(fresh.get(), CO_MESH_A_VERTEX_SOUP);
    sources_.offsets.assign(offsets.begin(), offsets.end());
    sources_.vertices.assign(vertices.begin(), vertices.end());
    const auto warnings = view<int32_t>(fresh.get(), CO_MESH_A_WARNINGS);
    results.assign(warnings.begin(), warnings.end());
    imported_ = std::move(fresh);
    imported_structure_ = mesh.structure();
}

Derived Model::derive_with(const Textures* with, int32_t stages) {
    Derived made = new_mesh();
    if (with != nullptr) {
        const Textures::Table table = with->table();
        check(co_mesh_set_mappings(made.get(), table.maps.data(), table.flags.data(), size32(table.maps.size())));
    }
    const EditMesh::Arrays& a = mesh.arrays();
    check(co_mesh_set_faces(made.get(), mesh.positions().data(), mesh.vertex_count(), a.ids.data(), size32(a.ids.size()),
                            a.offsets.data(), a.loops->data(), a.authored.data(), a.uvs->data(), mesh.face_id_bound(), stages));
    return made;
}

// ---- Deriving --------------------------------------------------------------------------------------------------------------

void Model::derive(bool structural, med_change& change) {
    if (deferred_ > 0) {
        waiting_ = true;
        waiting_structural_ |= structural;
        return;
    }
    Derived next;
    {
        const Timed timed(change.render_ns);
        if (imported_ != nullptr && imported_structure_ == mesh.structure()) {
            next = std::move(imported_);
            const Textures::Table table = textures.table();
            check(co_mesh_set_mappings(next.get(), table.maps.data(), table.flags.data(), size32(table.maps.size())));
            if (behind_) {  // vertices moved since the import
                std::vector<int32_t> all(static_cast<size_t>(mesh.vertex_count()));
                std::iota(all.begin(), all.end(), 0);
                check(co_mesh_move_vertices(next.get(), all.data(), mesh.positions().data(), size32(all.size()), nullptr));
            }
        } else {
            next = derive_with(&textures, 0);
        }
        check(co_mesh_build(next.get(), CO_MESH_STAGE_TRIANGULATE | CO_MESH_STAGE_RENDER));
    }
    {
        const Timed timed(change.topology_ns);
        check(co_mesh_build(next.get(), CO_MESH_STAGE_TOPOLOGY));
    }
    change.flags |= MED_DERIVED | (structural ? MED_STRUCTURE : 0);
    if (structural || !same_triangles(derived_.get(), next.get())) change.flags |= MED_TRIANGLES;
    ++change.derivations;
    derived_ = std::move(next);
    derived_structure_ = mesh.structure();
    imported_.reset();
    dragging_ = behind_ = false;
}

void Model::undefer(med_change& change) {
    if (deferred_ == 0 || --deferred_ > 0 || !waiting_) return;
    waiting_ = false;
    derive(std::exchange(waiting_structural_, false), change);
}

// Brings the derived mesh to the mesh's positions at these vertices. Returns CO_MESH_CHANGED_*.
int32_t Model::refresh(std::span<const int32_t> vertices, med_change& change) {
    if (vertices.empty()) return 0;
    const Timed timed(change.move_ns);
    std::vector<float> xyz(vertices.size() * 3);
    for (size_t i = 0; i < vertices.size(); ++i) put(xyz.data(), static_cast<int64_t>(i), mesh.position(vertices[i]));
    int32_t changed = 0;
    check(co_mesh_move_vertices(derived_.get(), vertices.data(), xyz.data(), size32(vertices.size()), &changed));
    if (changed == 0) return 0;
    change.flags |= MED_MOVED;
    if ((changed & CO_MESH_CHANGED_UVS) != 0) change.flags |= MED_UVS;
    if ((changed & CO_MESH_CHANGED_INDICES) != 0) change.flags |= MED_TRIANGLES;
    return changed;
}

void Model::move(std::span<const int32_t> vertices, const float* xyz, med_change& change) {
    std::vector<int32_t> moved;
    for (size_t i = 0; i < vertices.size(); ++i) {
        if (!mesh.has_vertex(vertices[i])) continue;
        mesh.move(vertices[i], at(xyz, static_cast<int64_t>(i)));
        moved.push_back(vertices[i]);
    }
    if (!live()) {
        behind_ = true;
        change.flags |= MED_STALE;
        return;
    }
    if (refresh(moved, change) == 0) return;
    dragging_ = true;

    // The corners of the faces it touched, in few enough pieces to upload one by one.
    constexpr int32_t kJoin = 256;
    const auto offsets = view<int32_t>(derived(), CO_MESH_A_LOOP_OFFSETS);
    std::vector<std::pair<int32_t, int32_t>> spans;  // first, end
    for (int32_t slot : view<int32_t>(derived(), CO_MESH_A_MOVED_FACES)) {
        const int32_t first = offsets[static_cast<size_t>(slot)], end = offsets[static_cast<size_t>(slot) + 1];
        if (!spans.empty() && first - spans.back().second <= kJoin) {
            spans.back().second = std::max(spans.back().second, end);
        } else {
            spans.emplace_back(first, end);
        }
    }
    if (spans.size() > MED_MAX_SPANS) spans = {{spans.front().first, spans.back().second}};
    change.span_count = size32(spans.size());
    for (size_t i = 0; i < spans.size(); ++i) {
        change.spans[i * 2] = spans[i].first;
        change.spans[i * 2 + 1] = spans[i].second - spans[i].first;
    }
}

void Model::follow(std::span<const int32_t> vertices, med_change& change) {
    if (!live() || behind_ || deferred_ > 0) {
        derive(false, change);
        return;
    }
    refresh(vertices, change);
    change.flags |= MED_MOVED | MED_WHOLE;
    dragging_ = false;
}

void Model::move_corners(const float* xyz, int32_t count, med_change& change) {
    const auto loops = view<int32_t>(derived(), CO_MESH_A_LOOP_VERTICES);
    if (loops.empty()) throw Refused(MED_ERR_RANGE, "nothing is derived");
    const auto n = std::min(static_cast<size_t>(std::max(0, count)), loops.size());
    for (size_t c = 0; c < n; ++c) mesh.move(loops[c], at(xyz, static_cast<int64_t>(c)));
    std::vector<int32_t> moved(loops.begin(), loops.begin() + static_cast<std::ptrdiff_t>(n));
    std::ranges::sort(moved);
    moved.erase(std::unique(moved.begin(), moved.end()), moved.end());
    follow(moved, change);
}

void Model::commit(med_change& change) {
    if (behind_ || !live() || deferred_ > 0) {
        derive(false, change);
    } else if (std::exchange(dragging_, false)) {
        change.flags |= MED_SETTLED;
    }
}

// ---- Edits of several kinds -----------------------------------------------------------------------------------------------------

int32_t Model::merge_coincident(std::span<const int32_t> dropped, med_change* change) {
    std::vector<bool> used(static_cast<size_t>(mesh.vertex_count()), false), lifted = used;
    mesh.each([&](const EditMesh::Face& f) {
        for (int32_t v : mesh.loop(f)) used[static_cast<size_t>(v)] = true;
    });
    for (int32_t v : dropped) {
        if (mesh.has_vertex(v)) lifted[static_cast<size_t>(v)] = true;
    }
    const PointGrid grid(mesh.positions(), kMatchEpsilon);
    std::map<int32_t, std::vector<int32_t>> onto;
    std::vector<int32_t> order;
    for (int32_t v : dropped) {
        if (!mesh.has_vertex(v)) continue;
        int32_t best = -1;
        float distance = kMatchEpsilon * kMatchEpsilon;
        grid.each_near(mesh.position(v), [&](int32_t other, float d) {
            const auto o = static_cast<size_t>(other);
            if (used[o] && !lifted[o] && (d < distance || (d == distance && other > best))) {
                best = other;
                distance = d;
            }
        });
        if (best < 0) continue;
        if (onto[best].empty()) order.push_back(best);
        onto[best].push_back(v);
    }
    int32_t merged = 0;
    for (int32_t target : order) {
        const Merged m = merge_vertices(mesh, target, onto[target]);
        merged += m.count;
        if (change == nullptr) continue;
        for (int32_t face : m.dropped) textures.unmap(face);
    }
    if (merged > 0 && change != nullptr) {
        change->flags |= MED_TEXTURES;
        derive(true, *change);
    }
    return merged;
}

void Model::bake(med_change& change) {
    {
        const Timed timed(change.bake_ns);
        parts.bake();
    }
    change.flags |= MED_BAKED;
    if (parts_only_) return;
    const Parts::Bake& baked = parts.last_bake();
    if (baked.mesh.vertex_count() == 0) {
        mesh = {};
        sources_ = {};
        forget_derived();
    } else {
        if (!baked.faces.empty()) {
            textures.renumber(baked.faces);
            change.flags |= MED_TEXTURES;
        }
        const Timed timed(change.import_ns);
        import(baked.mesh.view());
    }
    derive(true, change);
}

Snapshot Model::capture() {
    mesh.arrays();  // packs it: a snapshot is kept, and copied back as often as an edit is undone
    return {mesh, textures, sources_};
}

void Model::restore(const Snapshot& s, med_change& change) {
    textures.restore(s.textures);
    mesh = s.mesh;
    sources_ = s.sources;
    forget_derived();
    change.flags |= MED_TEXTURES;
    derive(true, change);
}

int32_t Model::adopt_authored_uvs(float tolerance) {
    std::vector<int32_t> adopted;
    std::vector<float> projected, scratch;
    mesh.each([&](const EditMesh::Face& f) {
        const Mapping* m = f.authored ? textures.mappings().find(f.id) : nullptr;
        if (m == nullptr || m->authored || !cenda::model::is_explicit(m->map)) return;
        const std::vector<V3> outline = mesh.outline(f);
        projected.resize(outline.size() * 2);
        cenda::model::project_uvs(outline.data(), f.count, {m->map.u0, m->map.v0, m->map.u1, m->map.v1, m->map.uv_rotation_degrees},
                                  projected.data(), scratch);
        const auto own = mesh.uvs(f);
        for (size_t i = 0; i < own.size(); ++i) {
            if (std::fabs(projected[i] - own[i]) > tolerance) {
                adopted.push_back(f.id);
                return;
            }
        }
    });
    for (int32_t face : adopted) {
        Mapping m = *textures.mappings().find(face);
        m.authored = true;
        textures.map(m);
    }
    return size32(adopted.size());
}

}  // namespace mason::edit
