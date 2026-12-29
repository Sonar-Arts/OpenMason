#include "parts.hpp"

#include "point_grid.hpp"

#include <algorithm>
#include <cctype>
#include <map>

namespace mason::edit {

using namespace cenda::model;

namespace {

bool blank(const char* s) {
    if (s == nullptr) return true;
    for (; *s != 0; ++s) {
        if (std::isspace(static_cast<unsigned char>(*s)) == 0) return false;
    }
    return true;
}

std::optional<std::string> text(const char* s) { return s != nullptr ? std::optional<std::string>(s) : std::nullopt; }

bool same(V3 a, V3 b) { return jfloat_equals(a.x, b.x) && jfloat_equals(a.y, b.y) && jfloat_equals(a.z, b.z); }

}  // namespace

// ---- Geometry, placement --------------------------------------------------------------------------------------------

Geometry Geometry::of(const med_geometry& g, const std::string& part) {
    const std::string what = "Part '" + part + "' geometry is ";
    if (g.vertex_count < 0 || g.index_count < 0 || g.triangle_count < 0 || g.face_count < 0 || g.positions == nullptr ||
        g.indices == nullptr) {
        throw Refused(MED_ERR_ARG, what + "missing vertices or indices");
    }
    for (int32_t i = 0; i < g.index_count; ++i) {
        if (g.indices[i] < 0 || g.indices[i] >= g.vertex_count) {
            throw Refused(MED_ERR_ARG, what + "inconsistent: index " + std::to_string(g.indices[i]) + " at position " +
                                           std::to_string(i) + " references a vertex outside 0.." +
                                           std::to_string(g.vertex_count - 1) +
                                           ": refusing to register it (this would corrupt every later mesh rebuild)");
        }
    }
    if (g.triangle_faces != nullptr && g.triangle_count != g.index_count / 3) {
        throw Refused(MED_ERR_ARG, what + "inconsistent: triangleToFaceId has " + std::to_string(g.triangle_count) +
                                       " entries for " + std::to_string(g.index_count / 3) + " triangles");
    }
    Geometry out;
    out.positions.assign(g.positions, g.positions + static_cast<size_t>(g.vertex_count) * 3);
    out.indices.assign(g.indices, g.indices + g.index_count);
    out.has_uvs = g.uvs != nullptr;
    if (out.has_uvs) out.uvs.assign(g.uvs, g.uvs + static_cast<size_t>(g.vertex_count) * 2);
    out.has_faces = g.triangle_faces != nullptr;
    if (out.has_faces) out.triangle_faces.assign(g.triangle_faces, g.triangle_faces + g.triangle_count);
    out.face_count = g.face_count;
    return out;
}

med_geometry Geometry::view() const {
    return {positions.data(),
            has_uvs ? uvs.data() : nullptr,
            indices.data(),
            has_faces ? triangle_faces.data() : nullptr,
            vertex_count(),
            size32(indices.size()),
            size32(triangle_faces.size()),
            face_count};
}

bool Geometry::operator==(const Geometry& o) const {
    auto same_floats = [](const std::vector<float>& a, const std::vector<float>& b) {
        return std::ranges::equal(a, b, jfloat_equals);
    };
    return same_floats(positions, o.positions) && same_floats(uvs, o.uvs) && indices == o.indices && triangle_faces == o.triangle_faces &&
           has_uvs == o.has_uvs && has_faces == o.has_faces && face_count == o.face_count;
}

Placement Placement::of(const float* v) {
    return {edit::at(v, 0), edit::at(v, 1), edit::at(v, 2), edit::at(v, 3)};
}

bool Placement::operator==(const Placement& o) const {
    return same(origin, o.origin) && same(position, o.position) && same(rotation, o.rotation) && same(scale, o.scale);
}

Matrix Placement::matrix() const {
    Matrix m;
    return m.translate(origin.x + position.x, origin.y + position.y, origin.z + position.z)
        .rotate(0, rotation.x)
        .rotate(1, rotation.y)
        .rotate(2, rotation.z)
        .scale(scale)
        .translate(-origin.x, -origin.y, -origin.z);
}

// ---- The list ---------------------------------------------------------------------------------------------------------

const Part& Parts::at(int32_t part) const {
    if (part < 0 || part >= count()) throw Refused(MED_ERR_RANGE, "no part " + std::to_string(part));
    return parts_[static_cast<size_t>(part)];
}

int32_t Parts::find(const std::string& id) const {
    const auto found = by_id_.find(id);
    return found != by_id_.end() ? found->second : -1;
}

void Parts::index() {
    by_id_.clear();
    for (int32_t i = 0; i < count(); ++i) by_id_[parts_[static_cast<size_t>(i)].id] = i;
    forget_worlds();
}

int32_t Parts::add(const med_part& part, Geometry geometry) {
    if (part.id == nullptr || by_id_.contains(part.id)) {
        throw Refused(MED_ERR_ARG, std::string("Missing or duplicate part ID: ") + (part.id != nullptr ? part.id : "null"));
    }
    Part p;
    p.id = part.id;
    p.name = blank(part.name) ? "Part " + std::to_string(++named_) : part.name;
    p.parent = text(part.parent);
    p.bone = text(part.bone);
    p.placement = {edit::at(part.origin, 0), edit::at(part.position, 0), edit::at(part.rotation, 0), edit::at(part.scale, 0)};
    p.visible = part.visible != 0;
    p.locked = part.locked != 0;
    p.geometry = Shared(std::move(geometry));
    p.revision = ++revisions_;
    parts_.push_back(std::move(p));
    index();
    return count() - 1;
}

int32_t Parts::duplicate(int32_t part, const std::string& id) {
    if (by_id_.contains(id)) throw Refused(MED_ERR_ARG, "Missing or duplicate part ID: " + id);
    Part p = at(part);
    p.id = id;
    p.name = p.name.value_or("null") + " Copy";
    p.parent.reset();
    p.bone.reset();
    p.placement.position = p.placement.position + V3{0.1f, 0, 0};  // so that it shows
    p.locked = false;
    p.range.reset();
    p.revision = ++revisions_;
    parts_.push_back(std::move(p));
    index();
    return count() - 1;
}

int32_t Parts::merge(std::span<const int32_t> parts, const std::string& id, const std::string& name) {
    Part merged;
    Geometry& all = merged.geometry.edit();
    combine(parts, true, all);
    for (int32_t face : all.triangle_faces) all.face_count = std::max(all.face_count, face + 1);
    std::vector<bool> gone(parts_.size(), false);
    for (int32_t part : parts) gone[static_cast<size_t>(part)] = true;
    size_t kept = 0;
    for (size_t i = 0; i < parts_.size(); ++i) {
        if (!gone[i] && parts_[i].id == id) throw Refused(MED_ERR_ARG, "Missing or duplicate part ID: " + id);
    }
    for (size_t i = 0; i < parts_.size(); ++i) {
        if (gone[i]) continue;
        if (kept != i) parts_[kept] = std::move(parts_[i]);
        ++kept;
    }
    parts_.resize(kept);
    merged.id = id;
    merged.name = blank(name.c_str()) ? "Merged" : name;
    merged.revision = ++revisions_;
    parts_.push_back(std::move(merged));
    index();
    return count() - 1;
}

void Parts::replace(std::span<const med_part> parts, std::span<const med_geometry> geometry) {
    Parts next;
    next.revisions_ = revisions_;
    for (size_t i = 0; i < parts.size(); ++i) {
        // Names stay as they are, also none.
        next.add(parts[i], Geometry::of(geometry[i], parts[i].name != nullptr ? parts[i].name : "null"));
        next.parts_.back().name = text(parts[i].name);
    }
    parts_ = std::move(next.parts_);
    revisions_ = next.revisions_;
    named_ = 0;
    index();
}

void Parts::remove(int32_t part) {
    const Part gone = at(part);
    for (Part& p : parts_) {
        if (p.parent == gone.id) p.parent = gone.parent;
    }
    if (gone.range) removed_.push_back(*gone.range);
    parts_.erase(parts_.begin() + part);
    index();
}

bool Parts::show(int32_t part, bool visible) {
    Part& p = mine(part);
    const bool changed = p.visible != visible;
    p.visible = visible;
    return changed;
}

bool Parts::attach(int32_t part, const char* parent) {
    Part& p = mine(part);
    const auto to = text(parent);
    if (p.parent == to || to == p.id) return false;
    // Up from the new parent: meeting the part again would close a circle.
    auto up = to;
    for (int32_t i = 0; up && i <= count(); ++i) {
        if (*up == p.id) return false;
        const auto found = by_id_.find(*up);
        if (found == by_id_.end()) break;
        up = parts_[static_cast<size_t>(found->second)].parent;
    }
    p.parent = to;
    forget_worlds();
    return true;
}

bool Parts::place(int32_t part, const Placement& placement) {
    Part& p = mine(part);
    if (p.locked || p.placement == placement) return false;
    p.placement = placement;
    forget_worlds();
    return true;
}

bool Parts::set_geometry(int32_t part, Geometry geometry) {
    Part& p = mine(part);
    if (p.locked) return false;
    p.geometry = Shared(std::move(geometry));
    p.revision = ++revisions_;
    return true;
}

bool Parts::set_positions(int32_t part, std::vector<float> positions) {
    Part& p = mine(part);
    if (p.locked) return false;
    p.geometry.edit().positions = std::move(positions);
    p.revision = ++revisions_;
    return true;
}

int32_t Parts::move_vertex(int32_t part, int32_t vertex, V3 to) {
    Part& p = mine(part);
    if (p.locked || vertex < 0 || vertex >= p.geometry->vertex_count()) return 0;
    Geometry& g = p.geometry.edit();
    float* xyz = g.positions.data();
    const V3 from = edit::at(xyz, vertex);
    int32_t moved = 0;
    for (int32_t v = 0; v < g.vertex_count(); ++v) {
        const V3 d = edit::at(xyz, v) - from;
        if (d.x * d.x + d.y * d.y + d.z * d.z < kPositionEpsilon * kPositionEpsilon) {
            put(xyz, v, to);
            ++moved;
        }
    }
    p.revision = ++revisions_;
    return moved;
}

void Parts::take(std::span<const Moved> moved) {
    struct Updates {
        std::vector<float> from;
        std::vector<V3> to;
    };
    std::map<int32_t, Updates> by_part;
    for (const Moved& m : moved) {
        std::vector<int32_t> done;
        for (int32_t vertex : m.vertices) {
            const auto owner = std::ranges::find_if(parts_, [&](const Part& p) { return p.range && p.range->has_vertex(vertex); });
            if (owner == parts_.end()) continue;
            const auto part = static_cast<int32_t>(owner - parts_.begin());
            const int32_t v = vertex - owner->range->vertex_start;
            if (std::ranges::find(done, part) != done.end() || v >= owner->geometry->vertex_count()) continue;
            done.push_back(part);
            Updates& u = by_part[part];
            const V3 from = edit::at(owner->geometry->positions.data(), v);
            u.from.insert(u.from.end(), {from.x, from.y, from.z});
            // The mesh holds the vertex where the part was baked, which is not always where it is shown.
            u.to.push_back((owner->unbaked ? *owner->unbaked : world(part).inverse()).point(m.to));
        }
    }
    for (auto& [part, u] : by_part) {
        Part& p = parts_[static_cast<size_t>(part)];
        const PointGrid old(u.from, kPositionEpsilon);
        Geometry& g = p.geometry.edit();
        float* xyz = g.positions.data();
        for (int32_t v = 0; v < g.vertex_count(); ++v) {
            int32_t last = -1;
            old.each_near(edit::at(xyz, v), [&](int32_t point, float distance_sq) {
                if (distance_sq < kPositionEpsilon * kPositionEpsilon) last = std::max(last, point);
            });
            if (last >= 0) put(xyz, v, u.to[static_cast<size_t>(last)]);
        }
        p.revision = ++revisions_;
    }
}

// ---- Undo ----------------------------------------------------------------------------------------------------------------

bool Part::same_as(const Part& o) const {
    return id == o.id && name == o.name && parent == o.parent && bone == o.bone && placement == o.placement && visible == o.visible &&
           locked == o.locked && (geometry.is(o.geometry) || *geometry == *o.geometry);
}

bool Parts::State::same_as(const State& o) const {
    return std::ranges::equal(parts, o.parts, [](const Part& a, const Part& b) { return a.same_as(b); });
}

bool Parts::restore(const State& to, const State* since) {
    auto in = [](const std::vector<Part>& list, const Part& p) -> const Part* {
        const auto found = std::ranges::find(list, p.id, &Part::id);
        return found != list.end() ? &*found : nullptr;
    };
    State next = to;
    if (since != nullptr) {
        std::vector<Part> kept;
        for (Part& p : next.parts) {
            const Part* now = in(parts_, p);
            const Part* then = in(since->parts, p);
            if (now == nullptr && then != nullptr) {  // removed afterwards
                if (p.range) next.removed.push_back(*p.range);
                continue;
            }
            if (now != nullptr && then != nullptr) {
                if (now->name != then->name) p.name = now->name;
                if (now->parent != then->parent) p.parent = now->parent;
                if (now->bone != then->bone) p.bone = now->bone;
                if (!(now->placement == then->placement)) p.placement = now->placement;
                if (now->visible != then->visible) p.visible = now->visible;
                if (now->locked != then->locked) p.locked = now->locked;
            }
            kept.push_back(std::move(p));
        }
        for (const Part& now : parts_) {
            if (in(to.parts, now) != nullptr || in(since->parts, now) != nullptr) continue;
            kept.push_back(now);  // added afterwards
            kept.back().range.reset();
        }
        next.parts = std::move(kept);
        next.named = std::max(next.named, named_);
    }
    const bool other = !std::ranges::equal(next.parts, to.parts, [](const Part& a, const Part& b) {
        return a.id == b.id && a.visible == b.visible;
    });
    parts_ = std::move(next.parts);
    removed_ = std::move(next.removed);
    named_ = next.named;
    index();
    return other || moved_since_bake();
}

// ---- What write_back made ------------------------------------------------------------------------------------------------

// The ranges of the parts in the mesh, as bake() gives them.
void Parts::lay_out() {
    Range next;
    for (Part& p : parts_) {
        const Geometry& g = *p.geometry;
        const bool there = p.baked.has_value();
        p.range = Range{there ? next.vertex_start : 0,         there ? g.vertex_count() : 0, there ? next.index_start : 0,
                        there ? size32(g.indices.size()) : 0, next.face_start,              g.face_count};
        if (there) {
            next.vertex_start += p.range->vertex_count;
            next.index_start += p.range->index_count;
        }
        next.face_start += g.face_count;
    }
}

void Parts::grow(std::vector<Growth> parts) {
    for (Growth& g : parts) {
        Part& p = parts_[static_cast<size_t>(g.part)];
        p.geometry = Shared(std::move(g.geometry));
        p.revision = ++revisions_;
    }
    lay_out();
}

// ---- Matrices ------------------------------------------------------------------------------------------------------------

const Matrix& Parts::world(int32_t part) {
    at(part);
    static const Matrix still;
    Part& p = parts_[static_cast<size_t>(part)];
    if (p.world) return *p.world;
    if (p.working_out) return still;  // a circle through something of the host's
    p.working_out = true;
    Matrix result = p.placement.matrix();
    if (p.parent) {
        if (const auto found = by_id_.find(*p.parent); found != by_id_.end()) {
            result = world(found->second) * result;
        } else if (const auto bone = bones_ != nullptr ? bones_->parent_frame(*p.parent, *this) : std::nullopt) {
            result = *bone * result;
        } else if (parents_ != nullptr) {
            float m[16];
            if (const int32_t known = parents_(user_, p.parent->c_str(), m); known >= 0) result = Matrix::of(m, known) * result;
        }
    }
    p.working_out = false;
    p.world = result;
    return *p.world;
}

bool Parts::moved_since_bake() {
    for (int32_t i = 0; i < count(); ++i) {
        const auto& baked = parts_[static_cast<size_t>(i)].baked;
        if (baked && !baked->same(world(i))) return true;
    }
    return false;
}

// ---- Baking ----------------------------------------------------------------------------------------------------------------

// Puts parts together, each at its world matrix (or where it alone would be). Sets no ranges but fills them for bake().
void Parts::combine(std::span<const int32_t> parts, bool own_placement, Geometry& out) {
    out.has_uvs = out.has_faces = true;
    int32_t faces = 0;
    for (int32_t i : parts) {
        const Matrix matrix = own_placement ? at(i).placement.matrix() : world(i);
        const Part& p = at(i);
        const Placement& w = p.placement;
        const bool moved = own_placement ? !(w.position.x == 0 && w.position.y == 0 && w.position.z == 0 && w.rotation.x == 0 &&
                                             w.rotation.y == 0 && w.rotation.z == 0 && w.scale.x == 1 && w.scale.y == 1 &&
                                             w.scale.z == 1)
                                         : !matrix.is_identity();
        const Geometry& g = *p.geometry;
        const int32_t first = out.vertex_count();
        const size_t first_index = out.indices.size();
        const int32_t first_face = own_placement ? faces : p.range->face_start;
        out.positions.insert(out.positions.end(), g.positions.begin(), g.positions.end());
        if (moved) {
            for (int32_t v = first; v < out.vertex_count(); ++v) {
                put(out.positions.data(), v, matrix.point(edit::at(out.positions.data(), v)));
            }
        }
        if (g.has_uvs) out.uvs.insert(out.uvs.end(), g.uvs.begin(), g.uvs.end());
        out.uvs.resize(static_cast<size_t>(out.vertex_count()) * 2, 0.0f);
        for (int32_t v : g.indices) out.indices.push_back(v + first);
        for (int32_t f : g.triangle_faces) out.triangle_faces.push_back(f + first_face);
        out.triangle_faces.resize(out.indices.size() / 3, 0);
        if (!own_placement) {
            parts_[static_cast<size_t>(i)].range = Range{first,      g.vertex_count(), size32(first_index), size32(g.indices.size()),
                                                         first_face, g.face_count};
        }
        faces += g.face_count;
    }
}

const Parts::Bake& Parts::bake() {
    ++bakes_;
    pending = false;
    bake_ = {};

    // Every part keeps a run of face ids, hidden or not, so that hiding one moves nobody's.
    IntMap<int32_t> renumbered;
    for (const Range& r : removed_) {
        for (int32_t f = 0; f < r.face_count; ++f) renumbered[r.face_start + f] = -1;
    }
    removed_.clear();
    int32_t faces = 0;
    std::vector<int32_t> visible;
    for (int32_t i = 0; i < count(); ++i) {
        Part& p = parts_[static_cast<size_t>(i)];
        const int32_t count = p.geometry->face_count;
        if (p.range && p.range->face_start != faces) {
            for (int32_t f = 0; f < std::min(p.range->face_count, count); ++f) renumbered[p.range->face_start + f] = faces + f;
        }
        p.range = Range{0, 0, 0, 0, faces, count};
        faces += count;
        p.baked.reset();
        p.unbaked.reset();
        if (!p.visible) continue;
        visible.push_back(i);
        p.baked = world(i);
        p.unbaked = p.baked->inverse();
    }
    renumbered.each([&](int32_t from, int32_t to) { bake_.faces.push_back({from, to}); });
    combine(visible, false, bake_.mesh);
    bake_.mesh.face_count = faces;
    return bake_;
}

}  // namespace mason::edit
