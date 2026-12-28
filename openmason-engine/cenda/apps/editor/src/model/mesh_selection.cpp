#include "model/mesh_selection.hpp"

#include "mason/model_edit.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <unordered_set>
#include <utility>
#include <vector>

namespace mason::editor {

namespace {

using Id = std::int32_t;
using EdgeEnd = std::array<Id, 2>;
using Vec4 = std::array<float, 4>;

struct Available {
    std::size_t vertices = 0, edges = 0;
    std::span<const Id> face_slots;

    explicit Available(const MeshDocument& d)
        : vertices(d.derived<float>(CO_MESH_A_VERTEX_POSITIONS).size() / 3),
          edges(d.derived<Id>(CO_MESH_A_EDGE_VERTICES).size() / 2),
          face_slots(d.derived<Id>(CO_MESH_A_FACE_SLOTS)) {}

    bool has(MeshMode mode, Id id) const {
        if (id < 0) return false;
        const auto at = static_cast<std::size_t>(id);
        switch (mode) {
            case MeshMode::vertices: return at < vertices;
            case MeshMode::edges: return at < edges;
            case MeshMode::faces: return at < face_slots.size() && face_slots[at] >= 0;
            case MeshMode::none: return false;
        }
        return false;
    }
};

Vec4 times(const Mat4& m, const Vec4& v) {
    Vec4 out;
    for (std::size_t r = 0; r < 4; ++r) out[r] = m[r] * v[0] + (m[r + 4] * v[1] + (m[r + 8] * v[2] + m[r + 12] * v[3]));
    return out;
}

struct Screen {
    float x = 0, y = 0;
    bool visible = false;
};

Screen project(const Mat4& mvp, float x, float y, float z, const Eye& eye) {
    const Vec4 clip = times(mvp, Vec4{x, y, z, 1.0f});
    if (clip[3] <= 0.0f) return {};
    const float ndc_x = clip[0] / clip[3], ndc_y = clip[1] / clip[3];
    return {(ndc_x + 1.0f) * 0.5f * eye.width, (1.0f - ndc_y) * 0.5f * eye.height, true};
}

using FaceWalk = Id (*)(const co_mesh*, Id, Id, Id*, Id);

// From quad to quad across the edges between them. The engine calls that a loop.
std::vector<Id> edges_across(const MeshDocument& d, Id edge) {
    std::vector<Id> out(static_cast<std::size_t>(std::max(0, med_edge_loop(d.derived(), edge, nullptr, 0))));
    med_edge_loop(d.derived(), edge, out.data(), static_cast<Id>(out.size()));
    return out;
}

// Straight on along the edges: where four meet, the one that has no face in common; along a border, the border. (The engine's med_edge_ring means
// this, but only ever goes one way.)
std::vector<Id> edges_along(const MeshDocument& d, Id edge) {
    const auto ends = d.derived<Id>(CO_MESH_A_EDGE_VERTICES), face_offsets = d.derived<Id>(CO_MESH_A_EDGE_FACE_OFFSETS), faces = d.derived<Id>(CO_MESH_A_EDGE_FACES),
               edge_offsets = d.derived<Id>(CO_MESH_A_VERTEX_EDGE_OFFSETS), at_vertex = d.derived<Id>(CO_MESH_A_VERTEX_EDGES);
    if (edge < 0 || static_cast<std::size_t>(edge) * 2 >= ends.size()) return {};
    const auto row = [](std::span<const Id> offsets, std::span<const Id> values, Id at) {
        const auto from = static_cast<std::size_t>(offsets[static_cast<std::size_t>(at)]);
        return values.subspan(from, static_cast<std::size_t>(offsets[static_cast<std::size_t>(at) + 1]) - from);
    };
    const auto next = [&](Id from, Id vertex) {
        const auto own = row(face_offsets, faces, from), around = row(edge_offsets, at_vertex, vertex);
        if (own.size() == 2 && around.size() != 4) return -1;
        for (const Id e : around) {
            const auto theirs = row(face_offsets, faces, e);
            if (e == from || theirs.size() != own.size()) continue;
            const bool beside = std::ranges::any_of(theirs, [&](Id f) { return std::ranges::contains(own, f); });
            if (own.size() == 1 || !beside) return e;
        }
        return -1;
    };
    std::vector<Id> out{edge};
    std::unordered_set<Id> seen{edge};
    for (std::size_t way = 0; way < 2; ++way) {
        Id vertex = ends[static_cast<std::size_t>(edge) * 2 + way];
        for (Id e = next(edge, vertex); e >= 0 && seen.insert(e).second; e = next(e, vertex)) {
            out.push_back(e);
            const auto at = static_cast<std::size_t>(e) * 2;
            vertex = ends[at] == vertex ? ends[at + 1] : ends[at];
        }
    }
    return out;
}

std::vector<Id> face_walk(FaceWalk walk, const co_mesh* mesh, Id face, Id edge) {
    const Id count = walk(mesh, face, edge, nullptr, 0);
    if (count <= 0) return {};
    std::vector<Id> out(static_cast<std::size_t>(count));
    const Id written = walk(mesh, face, edge, out.data(), count);
    if (written <= 0) return {};
    out.resize(static_cast<std::size_t>(std::min(count, written)));
    return out;
}

std::vector<bool> used_vertices(const MeshDocument& d) {
    const auto xyz = d.derived<float>(CO_MESH_A_VERTEX_POSITIONS);
    const auto offsets = d.derived<Id>(CO_MESH_A_VERTEX_CORNER_OFFSETS);
    std::vector<bool> used(xyz.size() / 3, false);
    for (std::size_t v = 0; v < used.size() && v + 1 < offsets.size(); ++v) used[v] = offsets[v + 1] > offsets[v];
    return used;
}

void fill_ends(const MeshDocument& d, const std::vector<Id>& ids, std::vector<EdgeEnd>& out) {
    out.clear();
    if (ids.empty()) return;
    out.reserve(ids.size());
    const auto edges = d.derived<Id>(CO_MESH_A_EDGE_VERTICES);
    for (const Id id : ids) {
        const auto at = static_cast<std::size_t>(id) * 2;
        Id a = edges[at], b = edges[at + 1];
        if (a > b) std::swap(a, b);
        out.push_back(EdgeEnd{a, b});
    }
}

void active_last(std::vector<Id>& ids, Id id) {
    const auto it = std::find(ids.begin(), ids.end(), id);
    if (it != ids.end()) std::rotate(it, it + 1, ids.end());
}

}  // namespace

void MeshSelection::set_mode(MeshMode mode) {
    if (mode_ == mode) return;
    mode_ = mode;
    if (!chosen_.empty()) changed();
    chosen_.clear();
    ends_.clear();
    homes_.clear();
}

bool MeshSelection::has(Id id) const { return std::find(chosen_.begin(), chosen_.end(), id) != chosen_.end(); }

void MeshSelection::remember(const MeshDocument& d) {
    ends_.clear();
    homes_.clear();
    if (mode_ == MeshMode::edges) fill_ends(d, chosen_, ends_);
    if (mode_ != MeshMode::faces || chosen_.empty()) return;
    const auto s = d.state();
    for (const Id face : chosen_) {
        const int part = s->part_of_face(face);
        if (part < 0) homes_.emplace_back("", face);
        else homes_.emplace_back(s->parts[static_cast<std::size_t>(part)].id, face - s->parts[static_cast<std::size_t>(part)].face_start);
    }
}

void MeshSelection::toggle(const MeshDocument& d, Id id) {
    if (mode_ == MeshMode::none) return;
    follow(d);
    const Available available(d);
    if (!available.has(mode_, id)) return;
    const auto it = std::find(chosen_.begin(), chosen_.end(), id);
    if (it == chosen_.end()) chosen_.push_back(id);
    else chosen_.erase(it);
    remember(d);
    changed();
}

void MeshSelection::choose(const MeshDocument& d, std::vector<Id> ids, bool more) {
    if (mode_ == MeshMode::none) return;
    follow(d);
    const Available available(d);
    const std::size_t total = ids.size() + (more ? chosen_.size() : 0);
    std::unordered_set<Id> seen;
    seen.reserve(total);
    std::vector<Id> next;
    next.reserve(total);
    // The last occurrence is the one that remains, at the end of the order.
    const auto collect_reverse = [&](const std::vector<Id>& input) {
        for (auto it = input.rbegin(); it != input.rend(); ++it) {
            const Id id = *it;
            if (available.has(mode_, id) && seen.insert(id).second) next.push_back(id);
        }
    };
    collect_reverse(ids);
    if (more) collect_reverse(chosen_);
    std::reverse(next.begin(), next.end());
    const bool list_changed = next != chosen_;
    chosen_ = std::move(next);
    remember(d);
    if (list_changed) changed();
}

void MeshSelection::clear() {
    if (chosen_.empty()) return;
    chosen_.clear();
    ends_.clear();
    homes_.clear();
    changed();
}

void MeshSelection::choose_all(const MeshDocument& d) {
    if (mode_ == MeshMode::none) return;
    std::vector<Id> ids;
    if (mode_ == MeshMode::vertices) {
        const auto used = used_vertices(d);
        for (std::size_t v = 0; v < used.size(); ++v) {
            if (used[v]) ids.push_back(static_cast<Id>(v));
        }
    } else if (mode_ == MeshMode::edges) {
        const auto edges = d.derived<Id>(CO_MESH_A_EDGE_VERTICES);
        ids.reserve(edges.size() / 2);
        for (std::size_t e = 0; e < edges.size() / 2; ++e) ids.push_back(static_cast<Id>(e));
    } else {
        const auto faces = d.derived<Id>(CO_MESH_A_FACE_IDS);
        ids.assign(faces.begin(), faces.end());
    }
    choose(d, std::move(ids));
}

void MeshSelection::choose_loop(const MeshDocument& d, Id edge, Id face, bool ring, bool more) {
    if (mode_ == MeshMode::none || edge == -1) return;
    if (mode_ == MeshMode::faces) {
        auto ids = face_walk(med_face_loop, d.derived(), face, edge);
        if (ids.empty()) ids.push_back(face);
        active_last(ids, face);
        choose(d, std::move(ids), more);
        return;
    }
    auto edges = ring ? edges_across(d, edge) : edges_along(d, edge);
    if (mode_ == MeshMode::edges) {
        active_last(edges, edge);
        choose(d, std::move(edges), more);
        return;
    }
    const auto ends = d.derived<Id>(CO_MESH_A_EDGE_VERTICES);
    std::vector<Id> ids;
    ids.reserve(edges.size() * 2);
    for (const Id e : edges) {
        const auto at = static_cast<std::size_t>(e) * 2;
        ids.push_back(ends[at]);
        ids.push_back(ends[at + 1]);
    }
    choose(d, std::move(ids), more);
}

void MeshSelection::choose_box(const MeshDocument& d, const Eye& eye, const Mat4& placed, std::array<float, 2> from,
                               std::array<float, 2> to, bool more) {
    if (mode_ == MeshMode::none) return;
    const Mat4 mvp = product(product(eye.projection, eye.view), placed);
    const float min_x = std::min(from[0], to[0]), max_x = std::max(from[0], to[0]);
    const float min_y = std::min(from[1], to[1]), max_y = std::max(from[1], to[1]);
    const auto inside = [&](const Screen& p) {
        return p.visible && p.x >= min_x && p.x <= max_x && p.y >= min_y && p.y <= max_y;
    };
    const auto xyz = d.derived<float>(CO_MESH_A_VERTEX_POSITIONS);
    std::vector<Id> ids;
    if (mode_ == MeshMode::vertices) {
        const auto used = used_vertices(d);
        for (std::size_t v = 0; v < used.size(); ++v) {
            if (!used[v]) continue;
            const auto at = v * 3;
            const Screen p = project(mvp, xyz[at], xyz[at + 1], xyz[at + 2], eye);
            if (inside(p)) ids.push_back(static_cast<Id>(v));
        }
    } else if (mode_ == MeshMode::edges) {
        const auto edges = d.derived<Id>(CO_MESH_A_EDGE_VERTICES);
        const std::size_t count = edges.size() / 2;
        ids.reserve(count);
        for (std::size_t e = 0; e < count; ++e) {
            const auto a = static_cast<std::size_t>(edges[e * 2]) * 3;
            const auto b = static_cast<std::size_t>(edges[e * 2 + 1]) * 3;
            const Screen pa = project(mvp, xyz[a], xyz[a + 1], xyz[a + 2], eye);
            const Screen pb = project(mvp, xyz[b], xyz[b + 1], xyz[b + 2], eye);
            if (inside(pa) && inside(pb)) ids.push_back(static_cast<Id>(e));
        }
    } else {
        const auto faces = d.derived<Id>(CO_MESH_A_FACE_IDS);
        const auto offsets = d.derived<Id>(CO_MESH_A_LOOP_OFFSETS);
        const auto loops = d.derived<Id>(CO_MESH_A_LOOP_VERTICES);
        ids.reserve(faces.size());
        for (std::size_t slot = 0; slot < faces.size(); ++slot) {
            const auto first = static_cast<std::size_t>(offsets[slot]);
            const auto last = static_cast<std::size_t>(offsets[slot + 1]);
            if (first == last) continue;
            Vec3 middle{};
            for (std::size_t c = first; c < last; ++c) {
                const auto at = static_cast<std::size_t>(loops[c]) * 3;
                for (std::size_t k = 0; k < 3; ++k) middle[k] += xyz[at + k];
            }
            const float count = static_cast<float>(last - first);
            for (float& f : middle) f /= count;
            const Screen p = project(mvp, middle[0], middle[1], middle[2], eye);
            if (inside(p)) ids.push_back(faces[slot]);
        }
    }
    choose(d, std::move(ids), more);
}

void MeshSelection::follow(const MeshDocument& d) {
    if (d.revision() == revision_) return;
    const bool renumbered = d.numbering() != numbering_;
    revision_ = d.revision();
    numbering_ = d.numbering();
    if (chosen_.empty()) return;
    std::vector<Id> next;
    if (mode_ == MeshMode::faces) {
        const Available available(d);
        const auto s = d.state();
        for (const auto& [part, face] : homes_) {
            const int place = part.empty() ? -1 : s->part(part);
            if (place < 0 && !part.empty()) continue;
            const Id id = place < 0 ? face : s->parts[static_cast<std::size_t>(place)].face_start + face;
            if (available.has(mode_, id)) next.push_back(id);
        }
    } else if (!renumbered && mode_ == MeshMode::vertices) {
        const auto used = used_vertices(d);
        for (const Id id : chosen_) {
            if (static_cast<std::size_t>(id) < used.size() && used[static_cast<std::size_t>(id)]) next.push_back(id);
        }
    } else if (!renumbered && mode_ == MeshMode::edges) {
        for (const EdgeEnd& ends : ends_) {
            if (const Id id = co_mesh_find_edge(d.derived(), ends[0], ends[1]); id >= 0) next.push_back(id);
        }
    }
    if (next == chosen_) return;
    chosen_ = std::move(next);
    remember(d);
    changed();
}

std::vector<Id> MeshSelection::vertices(const MeshDocument& d) const {
    if (mode_ == MeshMode::none || chosen_.empty()) return {};
    const auto xyz = d.derived<float>(CO_MESH_A_VERTEX_POSITIONS);
    const std::size_t vertex_count = xyz.size() / 3;
    std::vector<bool> used(vertex_count, false);
    const auto mark = [&](Id id) {
        if (id >= 0 && static_cast<std::size_t>(id) < vertex_count) used[static_cast<std::size_t>(id)] = true;
    };
    if (mode_ == MeshMode::vertices) {
        for (const Id id : chosen_) mark(id);
    } else if (mode_ == MeshMode::edges) {
        for (const auto& pair : ends_) {
            mark(pair[0]);
            mark(pair[1]);
        }
    } else {
        const auto slots = d.derived<Id>(CO_MESH_A_FACE_SLOTS);
        const auto offsets = d.derived<Id>(CO_MESH_A_LOOP_OFFSETS);
        const auto loops = d.derived<Id>(CO_MESH_A_LOOP_VERTICES);
        for (const Id face : chosen_) {
            if (face < 0 || static_cast<std::size_t>(face) >= slots.size()) continue;
            const Id slot = slots[static_cast<std::size_t>(face)];
            if (slot < 0 || static_cast<std::size_t>(slot) + 1 >= offsets.size()) continue;
            const auto first = static_cast<std::size_t>(offsets[static_cast<std::size_t>(slot)]);
            const auto last = static_cast<std::size_t>(offsets[static_cast<std::size_t>(slot) + 1]);
            for (std::size_t c = first; c < last; ++c) mark(loops[c]);
        }
    }
    std::vector<Id> out;
    for (std::size_t v = 0; v < used.size(); ++v) {
        if (used[v]) out.push_back(static_cast<Id>(v));
    }
    return out;
}

}  // namespace mason::editor
