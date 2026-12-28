#include "write_back.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <map>

namespace mason::edit {

std::span<const int32_t> Sources::of(int32_t vertex) const {
    if (vertex < 0 || static_cast<size_t>(vertex) + 1 >= offsets.size()) return {};
    const auto from = static_cast<size_t>(offsets[static_cast<size_t>(vertex)]);
    return {vertices.data() + from, static_cast<size_t>(offsets[static_cast<size_t>(vertex) + 1]) - from};
}

int32_t Renumbering::operator()(int32_t face) const {
    const auto made = std::ranges::lower_bound(made_, face, {}, &std::pair<int32_t, int32_t>::first);
    if (made != made_.end() && made->first == face) return made->second;
    const auto run = std::ranges::upper_bound(runs_, face, {}, &Run::start);
    if (run == runs_.begin() || face >= (run - 1)->end) return face;
    return face + (run - 1)->shift;
}

namespace {

struct Uv {
    float u, v;
    bool operator==(const Uv& o) const { return cenda::model::jfloat_equals(u, o.u) && cenda::model::jfloat_equals(v, o.v); }
};

// One part, being given the faces it got.
class Growing {
public:
    // vertex_at: the mesh vertex of each soup vertex.
    Growing(const EditMesh& mesh, const Sources& sources, const Part& part, const Edited& edited, std::span<const int32_t> vertex_at)
        : mesh_(mesh), sources_(sources), part_(part), range_(*part.range), edited_(edited), vertex_at_(vertex_at), out(*part.geometry) {
        if (!out.has_uvs) out.uvs.assign(static_cast<size_t>(out.vertex_count()) * 2, 0.0f);
        if (!out.has_faces) out.triangle_faces.assign(out.indices.size() / 3, 0);
        out.has_uvs = out.has_faces = true;
    }

    // Writes the faces anew: `wanted` is each face of the part that is no longer what it was, by its own number. A face takes
    // the place it had among the triangles; new ones come last.
    void write(const std::map<int32_t, Edited::Face>& wanted) {
        const std::vector<int32_t> indices = std::move(out.indices), faces = std::move(out.triangle_faces);
        out.indices.clear();
        out.triangle_faces.clear();
        for (size_t t = 0; t < faces.size(); ++t) {
            if (!wanted.contains(faces[t])) continue;
            for (size_t k = 0; k < 3; ++k) {
                const int32_t local = indices[t * 3 + k];
                before_[faces[t]].emplace(vertex_at_[static_cast<size_t>(range_.vertex_start + local)], local);
            }
        }
        std::map<int32_t, bool> done;
        for (size_t t = 0; t < faces.size(); ++t) {
            const auto edit = wanted.find(faces[t]);
            if (edit == wanted.end()) {
                out.indices.insert(out.indices.end(), &indices[t * 3], &indices[t * 3] + 3);
                out.triangle_faces.push_back(faces[t]);
            } else if (!std::exchange(done[faces[t]], true)) {
                write(edit->first, edit->second);
            }
        }
        for (const auto& [local, edit] : wanted) {
            if (!done.contains(local)) write(local, edit);
        }
    }

    // Soup vertices of the part that a mesh vertex got: (mesh vertex, the part's own number).
    const std::vector<std::pair<int32_t, int32_t>>& added() const { return added_; }

private:
    void write(int32_t local, const Edited::Face& edit) {
        const EditMesh::Face* face = mesh_.face(edit.face);
        if (face == nullptr) return;
        const auto loop = mesh_.loop(*face);
        const auto uvs = mesh_.uvs(*face);
        const auto from = before_.find(edit.from >= range_.face_start ? edit.from - range_.face_start : -1);
        const Corners* old = from != before_.end() ? &from->second : nullptr;

        std::vector<int32_t> own;
        std::vector<float> xyz(loop.size() * 3);
        for (size_t c = 0; c < loop.size(); ++c) {
            own.push_back(vertex(loop[c], {uvs[c * 2], uvs[c * 2 + 1]}, old));
            put(xyz.data(), static_cast<int64_t>(c), mesh_.position(loop[c]));
        }
        std::vector<int32_t> cut((loop.size() - 2) * 3);
        if (co_polygon_triangulate(xyz.data(), size32(loop.size()), cut.data(), nullptr) < 0) throw Refused(MED_ERR_ARG, co_last_error());
        for (int32_t corner : cut) out.indices.push_back(own[static_cast<size_t>(corner)]);
        out.triangle_faces.resize(out.triangle_faces.size() + loop.size() - 2, local);
    }

    using Corners = std::map<int32_t, int32_t>;  // of a face as it was: mesh vertex, the part's own

    Uv uv(int32_t own) const { return {out.uvs[static_cast<size_t>(own) * 2], out.uvs[static_cast<size_t>(own) * 2 + 1]}; }

    std::vector<int32_t> owned(int32_t v) const {
        std::vector<int32_t> own;
        for (int32_t s : sources_.of(v)) {
            if (range_.has_vertex(s)) own.push_back(s - range_.vertex_start);
        }
        for (const auto& [vertex, local] : added_) {
            if (vertex == v) own.push_back(local);
        }
        return own;
    }

    // The part's vertex for a corner. `old`: the corners of the face it came from.
    int32_t vertex(int32_t v, Uv at, const Corners* old) {
        const auto found = made_.find(v);
        if (found != made_.end()) {
            for (int32_t own : found->second) {
                if (uv(own) == at) return own;
            }
        }
        const std::vector<int32_t> own = owned(v);
        const int32_t was = old != nullptr && old->contains(v) ? old->at(v) : -1;
        if (was >= 0 && uv(was) == at) return was;
        for (int32_t o : own) {
            if (uv(o) == at) return o;
        }

        Geometry::Grown origin{};
        V3 p{};
        if (was >= 0 || !own.empty()) {
            const int32_t same = was >= 0 ? was : own[0];
            origin = {same, same, 0.0f};
            p = edit::at(out.positions.data(), same);
        } else {
            p = part_.unbaked->point(mesh_.position(v));
            origin = origin_of(v, p, old);
            if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) {  // a part scaled to nothing
                p = edit::at(out.positions.data(), origin.a);
            }
        }
        const int32_t made = out.vertex_count();
        out.positions.insert(out.positions.end(), {p.x, p.y, p.z});
        out.uvs.insert(out.uvs.end(), {at.u, at.v});
        out.grown.push_back(origin);
        added_.emplace_back(v, made);
        made_[v].push_back(made);
        return made;
    }

    // Which of the part's vertices a new one lies between.
    Geometry::Grown origin_of(int32_t v, V3 p, const Corners* old) const {
        auto end = [&](int32_t of) {
            if (old != nullptr && old->contains(of)) return old->at(of);
            const std::vector<int32_t> own = owned(of);
            return own.empty() ? -1 : own[0];
        };
        for (const Edited::Vertex& e : edited_.vertices) {
            if (e.vertex != v) continue;
            const int32_t a = end(e.a), b = end(e.b);
            if (a >= 0 && b >= 0) return {a, b, e.t};
            break;
        }
        // Another part's vertex: the nearest of the face, or of all.
        int32_t nearest = 0;
        float distance = std::numeric_limits<float>::max();
        auto try_one = [&](int32_t own) {
            const float d = cenda::model::jlensq(edit::at(out.positions.data(), own) - p);
            if (d < distance) nearest = own, distance = d;
        };
        if (old != nullptr) {
            for (const auto& [vertex, own] : *old) try_one(own);
        } else {
            for (int32_t own = 0; own < out.vertex_count(); ++own) try_one(own);
        }
        return {nearest, nearest, 0.0f};
    }

    const EditMesh& mesh_;
    const Sources& sources_;
    const Part& part_;
    const Range range_;
    const Edited& edited_;
    std::span<const int32_t> vertex_at_;
    std::map<int32_t, Corners> before_;            // by the part's face
    std::map<int32_t, std::vector<int32_t>> made_;  // by mesh vertex
    std::vector<std::pair<int32_t, int32_t>> added_;

public:
    Geometry out;
};

// The faces' UVs as they are drawn, for those that have none of their own: in a part every face has its own.
void give_uvs(EditMesh& mesh, const Textures& textures, const Edited& edited) {
    std::vector<float> uvs, scratch;
    for (const Edited::Face& e : edited.faces) {
        const EditMesh::Face* face = mesh.face(e.face);
        if (face == nullptr || face->authored) continue;
        cenda::model::Region region;
        if (const Mapping* m = textures.mappings().find(e.face)) {
            region = {m->map.u0, m->map.v0, m->map.u1, m->map.v1, m->map.uv_rotation_degrees};
        }
        const std::vector<V3> outline = mesh.outline(*face);
        uvs.resize(outline.size() * 2);
        cenda::model::project_uvs(outline.data(), face->count, region, uvs.data(), scratch);
        const auto loop = mesh.loop(*face);
        mesh.set_loop(e.face, std::vector<int32_t>(loop.begin(), loop.end()), uvs.data());
    }
}

}  // namespace

Renumbering write_back(EditMesh& mesh, Textures& textures, Sources& sources, Parts& parts, const Edited& edited) {
    const std::vector<Part>& all = parts.all();
    std::vector<int32_t> visible;
    for (int32_t i = 0; i < parts.count(); ++i) {
        if (all[static_cast<size_t>(i)].range && all[static_cast<size_t>(i)].baked) visible.push_back(i);
    }
    if (visible.empty() || edited.faces.empty()) return {};
    auto range = [&](int32_t part) -> const Range& { return *all[static_cast<size_t>(part)].range; };

    give_uvs(mesh, textures, edited);

    // ---- Whose each face is
    std::map<int32_t, int32_t> made_in;  // new face, part
    auto part_of_soup = [&](int32_t s) {
        const auto found = std::ranges::find_if(visible, [&](int32_t p) { return range(p).has_vertex(s); });
        return found != visible.end() ? *found : -1;
    };
    auto part_of_vertices = [&](int32_t face) {
        const EditMesh::Face* f = mesh.face(face);
        if (f == nullptr) return visible[0];
        const auto loop = mesh.loop(*f);
        auto has = [&](int32_t part, int32_t v) {
            return std::ranges::any_of(sources.of(v), [&](int32_t s) { return range(part).has_vertex(s); });
        };
        for (int32_t p : visible) {
            if (std::ranges::all_of(loop, [&](int32_t v) { return has(p, v); })) return p;
        }
        const auto first = sources.of(loop[0]);
        return first.empty() ? visible[0] : std::max(visible[0], part_of_soup(first[0]));
    };
    auto part_of = [&](int32_t face) {
        if (const auto made = made_in.find(face); made != made_in.end()) return made->second;
        const auto found = std::ranges::find_if(visible, [&](int32_t p) {
            return face >= range(p).face_start && face < range(p).face_start + range(p).face_count;
        });
        return found != visible.end() ? *found : -1;
    };

    std::map<int32_t, std::map<int32_t, Edited::Face>> wanted;  // by part, by the part's own face
    std::map<int32_t, int32_t> faces;                            // how many ids each such part takes up now
    std::map<int32_t, std::pair<int32_t, int32_t>> made;         // new face: part, its own number there
    for (const Edited::Face& e : edited.faces) {
        if (e.from == e.face && !made.contains(e.face)) {
            const int32_t part = part_of(e.face);
            if (part >= 0) wanted[part].insert_or_assign(e.face - range(part).face_start, e);
            continue;
        }
        if (made.contains(e.face)) continue;  // made and then changed: what counts is what it is now
        int32_t part = e.from >= 0 ? part_of(e.from) : part_of_vertices(e.face);
        if (part < 0) part = visible[0];
        const int32_t own = faces.try_emplace(part, range(part).face_count).first->second++;
        made_in[e.face] = part;
        made[e.face] = {part, own};
        wanted[part][own] = e;
    }

    // ---- The parts
    int32_t soup = 0;
    for (int32_t p : visible) soup = std::max(soup, range(p).vertex_start + range(p).vertex_count);
    std::vector<int32_t> vertex_at(static_cast<size_t>(soup), -1);
    for (int32_t v = 0; v < mesh.vertex_count(); ++v) {
        for (int32_t s : sources.of(v)) {
            if (s < soup) vertex_at[static_cast<size_t>(s)] = v;
        }
    }
    std::vector<Parts::Growth> grown;
    std::map<int32_t, std::vector<std::pair<int32_t, int32_t>>> added;  // by mesh vertex: part, its own number
    for (const auto& [part, list] : wanted) {
        Growing growing(mesh, sources, all[static_cast<size_t>(part)], edited, vertex_at);
        growing.write(list);
        if (const auto more = faces.find(part); more != faces.end()) growing.out.face_count = more->second;
        for (const auto& [v, own] : growing.added()) added[v].emplace_back(part, own);
        grown.push_back({part, std::move(growing.out)});
    }
    std::vector<Range> before;
    for (const Part& p : all) before.push_back(p.range.value_or(Range{}));
    parts.grow(std::move(grown));

    // ---- What goes by their numbers
    Sources next;
    next.offsets.assign(1, 0);
    for (int32_t v = 0; v < mesh.vertex_count(); ++v) {
        const size_t first = next.vertices.size();
        for (int32_t s : sources.of(v)) {
            const auto owner = std::ranges::find_if(visible, [&](int32_t p) { return before[static_cast<size_t>(p)].has_vertex(s); });
            if (owner == visible.end()) continue;
            next.vertices.push_back(s - before[static_cast<size_t>(*owner)].vertex_start + range(*owner).vertex_start);
        }
        if (const auto more = added.find(v); more != added.end()) {
            for (const auto& [part, own] : more->second) next.vertices.push_back(range(part).vertex_start + own);
        }
        std::sort(next.vertices.begin() + static_cast<std::ptrdiff_t>(first), next.vertices.end());
        next.offsets.push_back(size32(next.vertices.size()));
    }
    sources = std::move(next);

    Renumbering to;
    for (const auto& [face, place] : made) {
        const int32_t id = range(place.first).face_start + place.second;
        if (id != face) to.made_.emplace_back(face, id);
    }
    int32_t bound = 0;
    for (size_t p = 0; p < all.size(); ++p) {
        const int32_t shift = all[p].range->face_start - before[p].face_start;
        if (shift != 0) to.runs_.push_back({before[p].face_start, before[p].face_start + before[p].face_count, shift});
        bound = all[p].range->face_start + all[p].range->face_count;
    }
    std::ranges::sort(to.made_);

    std::vector<Textures::Renumbered> mappings;
    textures.mappings().each([&](int32_t face, const Mapping&) {
        if (to(face) != face) mappings.push_back({face, to(face)});
    });
    textures.renumber(mappings);
    // By part, as a bake puts them: whoever writes the mesh gives each part one run of it.
    if (!to.empty() || visible.size() > 1) {
        std::vector<int32_t> starts;
        for (int32_t p : visible) starts.push_back(range(p).face_start);
        mesh.renumber(to, [&](int32_t id) { return std::ranges::upper_bound(starts, id) - starts.begin(); }, bound);
    } else {
        mesh.reserve_ids(bound);
    }
    return to;
}

}  // namespace mason::edit
