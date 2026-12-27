#include "edit_mesh.hpp"

#include <algorithm>

namespace mason::edit {

int32_t EditMesh::add_vertex(V3 p) {
    if (vertex_count() >= INT32_MAX / 3) throw Refused(MED_ERR_RANGE, "too many vertices");
    positions_.insert(positions_.end(), {p.x, p.y, p.z});
    changed();
    return vertex_count() - 1;
}

const EditMesh::Face* EditMesh::face(int32_t id) const {
    if (id < 0 || id >= size32(slots_.size())) return nullptr;
    const int32_t slot = slots_[static_cast<size_t>(id)];
    return slot >= 0 ? &faces_[static_cast<size_t>(slot)] : nullptr;
}

std::vector<V3> EditMesh::outline(const Face& f) const {
    std::vector<V3> out;
    out.reserve(static_cast<size_t>(f.count));
    for (int32_t v : loop(f)) out.push_back(position(v));
    return out;
}

std::string EditMesh::objection(std::span<const int32_t> loop) const {
    if (loop.size() < 3) return "Face loop must have >= 3 vertices: " + std::to_string(loop.size());
    for (int32_t v : loop) {
        if (!has_vertex(v)) return "Loop references invalid vertex id " + std::to_string(v);
    }
    std::vector<int32_t> sorted(loop.begin(), loop.end());
    std::sort(sorted.begin(), sorted.end());
    const auto twice = std::adjacent_find(sorted.begin(), sorted.end());
    return twice == sorted.end() ? std::string() : "Loop repeats vertex id " + std::to_string(*twice);
}

void EditMesh::store(Face& f, std::span<const int32_t> loop, const float* uvs) {
    f.start = size32(loops_.size());
    f.count = size32(loop.size());
    f.authored = uvs != nullptr;
    loops_.insert(loops_.end(), loop.begin(), loop.end());
    if (uvs != nullptr) {
        uvs_.insert(uvs_.end(), uvs, uvs + loop.size() * 2);
    } else {
        uvs_.resize(loops_.size() * 2, 0.0f);
    }
    changed();
}

int32_t EditMesh::add_face(int32_t id, std::span<const int32_t> loop, const float* uvs) {
    if (id < 0) id = next_id_;
    if (id >= cenda::model::kMaxFaceId) throw Refused(MED_ERR_RANGE, "face id " + std::to_string(id) + " >= 2^26");
    if (face(id) != nullptr) throw Refused(MED_ERR_ARG, "Face id already in use: " + std::to_string(id));
    if (const std::string why = objection(loop); !why.empty()) throw Refused(MED_ERR_ARG, why);
    if (static_cast<size_t>(id) >= slots_.size()) slots_.resize(static_cast<size_t>(id) + 1, -1);
    slots_[static_cast<size_t>(id)] = size32(faces_.size());
    faces_.push_back({id, 0, 0, false});
    store(faces_.back(), loop, uvs);
    ++live_;
    next_id_ = std::max(next_id_, id + 1);
    return id;
}

void EditMesh::set_loop(int32_t id, std::span<const int32_t> loop, const float* uvs) {
    if (face(id) == nullptr) throw Refused(MED_ERR_RANGE, "No such face: " + std::to_string(id));
    if (const std::string why = objection(loop); !why.empty()) throw Refused(MED_ERR_ARG, why);
    store(faces_[static_cast<size_t>(slots_[static_cast<size_t>(id)])], loop, uvs);
}

bool EditMesh::remove_face(int32_t id) {
    if (face(id) == nullptr) return false;
    faces_[static_cast<size_t>(slots_[static_cast<size_t>(id)])].count = 0;
    slots_[static_cast<size_t>(id)] = -1;
    --live_;
    changed();
    return true;
}

void EditMesh::take(const co_mesh* imported) {
    const auto ids = view<int32_t>(imported, CO_MESH_A_FACE_IDS);
    const auto offsets = view<int32_t>(imported, CO_MESH_A_LOOP_OFFSETS);
    const auto loops = view<int32_t>(imported, CO_MESH_A_LOOP_VERTICES);
    const auto uvs = view<float>(imported, CO_MESH_A_LOOP_UVS);
    const auto flags = view<int32_t>(imported, CO_MESH_A_FACE_FLAGS);
    const auto positions = view<float>(imported, CO_MESH_A_VERTEX_POSITIONS);
    positions_.assign(positions.begin(), positions.end());
    loops_.assign(loops.begin(), loops.end());
    uvs_.assign(uvs.begin(), uvs.end());
    faces_.clear();
    faces_.reserve(ids.size());
    next_id_ = 0;
    for (int32_t id : ids) next_id_ = std::max(next_id_, id + 1);
    slots_.assign(static_cast<size_t>(next_id_), -1);
    for (size_t f = 0; f < ids.size(); ++f) {
        slots_[static_cast<size_t>(ids[f])] = size32(f);
        faces_.push_back({ids[f], offsets[f], offsets[f + 1] - offsets[f], (flags[f] & CO_MESH_FACE_AUTHORED_UVS) != 0});
    }
    live_ = size32(ids.size());
    changed();
}

// Edited loops go to the end of the pool. This puts them back in face order without gaps.
void EditMesh::compact() {
    std::vector<int32_t> loops;
    std::vector<float> uvs;
    loops.reserve(loops_.size());
    uvs.reserve(uvs_.size());
    size_t kept = 0;
    for (Face f : faces_) {
        if (f.count == 0) continue;
        const auto from = static_cast<size_t>(f.start), n = static_cast<size_t>(f.count);
        f.start = size32(loops.size());
        loops.insert(loops.end(), &loops_[from], &loops_[from] + n);
        uvs.insert(uvs.end(), &uvs_[from * 2], &uvs_[from * 2] + n * 2);
        slots_[static_cast<size_t>(f.id)] = size32(kept);
        faces_[kept++] = f;
    }
    faces_.resize(kept);
    loops_ = std::move(loops);
    uvs_ = std::move(uvs);
}

const EditMesh::Arrays& EditMesh::arrays() {
    if (!arrays_current_) {
        compact();
        arrays_.ids.clear();
        arrays_.authored.clear();
        arrays_.offsets.assign(1, 0);
        for (const Face& f : faces_) {
            arrays_.ids.push_back(f.id);
            arrays_.authored.push_back(f.authored ? 1 : 0);
            arrays_.offsets.push_back(f.start + f.count);
        }
        arrays_current_ = true;
    }
    arrays_.loops = &loops_;  // here, not in compact(): the mesh may be a copy
    arrays_.uvs = &uvs_;
    return arrays_;
}

namespace {

bool same_floats(std::span<const float> a, std::span<const float> b) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), cenda::model::jfloat_equals);
}

}  // namespace

bool EditMesh::same_as(const EditMesh& o) const {
    if (live_ != o.live_ || !same_floats(positions_, o.positions_)) return false;
    bool same = true;
    each([&](const Face& f) {
        if (!same) return;
        const Face* g = o.face(f.id);
        same = g != nullptr && f.authored == g->authored && std::ranges::equal(loop(f), o.loop(*g)) &&
               same_floats(uvs(f), o.uvs(*g));
    });
    return same;
}

}  // namespace mason::edit
