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

std::span<const int32_t> Model::sources_at(int32_t corner) const {
    const auto loops = view<int32_t>(derived(), CO_MESH_A_LOOP_VERTICES);
    if (corner < 0 || corner >= size32(loops.size())) return {};
    return sources_.of(loops[static_cast<size_t>(corner)]);
}

// ---- Getting a mesh -----------------------------------------------------------------------------------------------------

void Model::copy_mesh(const Model& from) {
    mesh = EditMesh(from.mesh);
    sources_ = {};
    of_parts_ = false;
    forget_derived();
}

void Model::import(const med_geometry& soup) {
    Derived fresh = new_mesh();
    const bool uvs = soup.uvs != nullptr;
    check(co_mesh_import(fresh.get(), soup.positions, soup.vertex_count, soup.uvs, uvs ? int64_t{soup.vertex_count} * 2 : 0,
                         soup.indices, soup.index_count, soup.triangle_faces,
                         soup.triangle_faces != nullptr ? soup.triangle_count : 0, cenda::model::kPositionEpsilon, 0));
    mesh.take(fresh.get());
    of_parts_ = false;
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
    if (derived_ != nullptr) shading.sync_outgoing(derived_.get());
    derived_ = std::move(next);
    derived_structure_ = mesh.structure();
    imported_.reset();
    dragging_ = behind_ = false;
    reshade(change);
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
    if (!shading.empty()) {  // the stores catch up when somebody asks for the normals
        normals_current_ = false;
        change.flags |= MED_NORMALS;
    }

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
    shading.sync_outgoing(derived_.get());
    refresh(vertices, change);
    change.flags |= MED_MOVED | MED_WHOLE;
    dragging_ = false;
    reshade(change);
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
        reshade(change);
    }
}

// ---- Shading ------------------------------------------------------------------------------------------------------------------

Shading::View Model::shaded() const {
    Shading::View v{derived_.get(), {}};
    for (const Part& p : parts.all()) {
        if (p.range) v.spans.push_back({p.id, p.range->face_start, p.range->face_count});
    }
    return v;
}

void Model::reshade(med_change& change) {
    if (shading.empty() && normals_.empty()) return;
    shading.sync(shaded());
    shading_changed(change);
}

void Model::shading_changed(med_change& change) {
    normals_current_ = false;
    change.flags |= MED_NORMALS;
}

const std::vector<int16_t>* Model::corner_normals(int32_t changed[2]) {
    changed[0] = changed[1] = 0;
    if (!normals_current_ || normals_revision_ != shading.revision()) {
        const std::vector<int16_t>* now = shading.corner_normals(shaded());
        normals_current_ = true;
        normals_revision_ = shading.revision();
        if (now == nullptr) {
            normals_.clear();
        } else if (now->size() != normals_.size()) {
            normals_ = *now;
            changed[1] = size32(normals_.size() / 2);
        } else if (const auto first = std::ranges::mismatch(*now, normals_).in1; first != now->end()) {
            size_t end = now->size();
            while ((*now)[end - 1] == normals_[end - 1]) --end;
            const auto from = static_cast<size_t>(first - now->begin()) / 2;
            changed[0] = size32(from);
            changed[1] = size32((end + 1) / 2 - from);
            normals_ = *now;
        }
    }
    return normals_.empty() ? nullptr : &normals_;
}

Renumbering Model::finish(const Edited& edited, med_change& change) {
    Renumbering to;
    if (of_parts_ && !edits_stay_) {
        to = write_back(mesh, textures, sources_, parts, edited);
        change.flags |= MED_BAKED;
        if (!to.empty()) change.flags |= MED_TEXTURES;
        rig_follows(change);
    }
    derive(true, change);
    return to;
}

void Model::take_back(std::span<const int32_t> vertices) {
    if (!of_parts_ || edits_stay_) return;
    std::vector<Parts::Moved> moved;
    for (int32_t v : vertices) {
        if (!mesh.has_vertex(v)) continue;
        const V3 at = mesh.position(v);
        // One that is where it was baked keeps its number in the part: there and back again would not give the same.
        const bool there = std::ranges::all_of(sources_.of(v), [&](int32_t s) {
            const auto part = std::ranges::find_if(parts.all(), [&](const Part& p) { return p.range && p.range->has_vertex(s); });
            if (part == parts.all().end() || !part->baked) return true;
            const V3 p = part->baked->point(edit::at(part->geometry->positions.data(), s - part->range->vertex_start));
            return p.x == at.x && p.y == at.y && p.z == at.z;
        });
        if (!there) moved.push_back({sources_.of(v), at});
    }
    parts.take(moved);
    rigging.follow(parts);  // their number stays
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
    Edited edited;
    for (int32_t target : order) {
        const Merged m = merge_vertices(mesh, target, onto[target]);
        merged += m.count;
        for (int32_t face : m.rewritten) edited.faces.push_back({face, face});
        for (int32_t face : m.dropped) edited.faces.push_back({face, face});
        if (change == nullptr) continue;
        for (int32_t face : m.dropped) textures.unmap(face);
    }
    if (merged > 0 && change != nullptr) {
        change->flags |= MED_TEXTURES;
        finish(edited, *change);
    }
    return merged;
}

void Model::bake(med_change& change) {
    {
        const Timed timed(change.bake_ns);
        parts.bake();
    }
    change.flags |= MED_BAKED;
    rig_follows(change);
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
        of_parts_ = true;
        // A part keeps ids of faces it lost, and one that is hidden all of its own.
        if (!edits_stay_) mesh.reserve_ids(baked.mesh.face_count);
    }
    derive(true, change);
}

void Model::moved(med_change& change) {
    if (parts.holds > 0) parts.pending = true;
    else bake(change);
}

void Model::bones_changed(med_change& change) {
    change.flags |= MED_BONES;
    parts.forget_worlds();
    if (parts.moved_since_bake()) moved(change);
}

Snapshot Model::capture() {
    mesh.arrays();  // packs it: a snapshot is kept, and copied back as often as an edit is undone
    return {mesh, textures, sources_, parts.capture(), shading.capture(shaded()), rigging.capture(), of_parts_};
}

void Model::restore(const Snapshot& s, const Snapshot* since, med_change& change) {
    textures.restore(s.textures);
    mesh = s.mesh;
    sources_ = s.sources;
    of_parts_ = s.of_parts;
    forget_derived();
    change.flags |= MED_TEXTURES | rigging.restore(s.rigging);  // before the parts: they hang from the bones
    bool elsewhere = false;
    if (!edits_stay_) {
        elsewhere = parts.restore(s.parts, since != nullptr ? &since->parts : nullptr);
        change.flags |= MED_BAKED;
    }
    rigging.adopt(parts);
    derive(true, change);
    shading.restore(s.shading, shaded());
    shading_changed(change);
    if (elsewhere && of_parts_) bake(change);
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
