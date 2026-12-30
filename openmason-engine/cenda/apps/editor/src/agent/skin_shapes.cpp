#include "agent/skin_shapes.hpp"

#include "agent/args.hpp"
#include "agent/json_text.hpp"
#include "agent/model_parts.hpp"

#include <algorithm>

namespace mason::editor::agent {

namespace {

const MeshState::Part& at(const MeshState& s, int part) { return s.parts[static_cast<std::size_t>(part)]; }
const MeshState::Key& key_at(const MeshState& s, int key) { return s.keys[static_cast<std::size_t>(key)]; }
const MeshState::Group& group_at(const MeshState& s, int group) { return s.groups[static_cast<std::size_t>(group)]; }

template <typename Named>
std::vector<std::string> names_of(const std::vector<Named>& all) {
    std::vector<std::string> out;
    for (const Named& x : all) out.push_back(x.name);
    return out;
}

int size32(std::size_t n) { return static_cast<int>(n); }

// The places of keys and groups; -1: none. Whatever their case, when none is called exactly so.
int find_key(const MeshDocument& d, const std::string& name) { return std::max(-1, med_key_find(d.model(), name.c_str())); }
int find_group(const MeshDocument& d, const std::string& name) { return std::max(-1, med_group_find(d.model(), name.c_str())); }

int need_key(const MeshDocument& d, const std::string& name) {
    if (const int k = find_key(d, name); k >= 0) return k;
    throw unknown_entity("shape key", name, names_of(d.state()->keys), "morph_list");
}
int need_group(const MeshDocument& d, const std::string& name) {
    if (const int g = find_group(d, name); g >= 0) return g;
    throw unknown_entity("vertex group", name, names_of(d.state()->groups), "vgroup_list");
}

std::vector<PartPoints::Row> same_points(const MeshDocument& d, int part, const std::vector<int>& vertices) {
    return PartPoints(d.model(), part_mesh(d.model(), static_cast<std::size_t>(part)).part).with_same_point(vertices);
}

// What the two kinds of tools have in common.
class OnModel {
public:
    explicit OnModel(const Services& s) : main_(s.main), desk_(s.models) {}

protected:
    template <typename F>
    Reply on(F&& what) const {
        return main_.run([&]() -> Reply {
            const auto d = need_model(desk_);
            preview().keep(*d->state());  // undo may have taken some away
            return what(*d);
        });
    }
    ShapePreview& preview() const {
        ShapePreview* const p = desk_->preview();
        return p ? *p : none_;
    }
    // One step. What the picture shows stays with a key or group that gets another name: `renamed` gives both, "" = none did.
    void edit(MeshDocument& d, const std::string& label, const std::function<void(MeshDocument::Edit&)>& what, const std::function<std::pair<std::string, std::string>()>& renamed) const {
        d.edit(label, what);
        if (const auto [from, to] = renamed(); !from.empty() && from != to) preview().renamed(from, to);
        preview().keep(*d.state());
    }

private:
    MainThread& main_;
    ModelDesk* desk_;
    mutable ShapePreview none_;
};

// ---- Shape keys ----------------------------------------------------------------------------------------------------------------------

class Keys : OnModel {
public:
    using OnModel::OnModel;

    Reply list(const Value& args) const {
        const auto key = text_of(args, "key"), part = text_of(args, "part");
        return on([&](MeshDocument& d) -> Reply {
            const auto s = d.state();
            Fields out;
            if (!key) {
                Array all;
                for (int k = 0; k < size32(s->keys.size()); ++k) all.push_back(view(d, k));
                return out.add("keys", std::move(all)).add("capturing", med_key_begun(d.model()) == 1);
            }
            const int k = need_key(d, *key);
            out.add("key", view(d, k));
            if (!part) return out;
            const std::string& id = at(*s, skinned_part(*s, *part)).id;
            Array rows;
            med_moves m{};
            for (int n = 0; n < key_at(*s, k).parts && med_key_moves(d.model(), k, n, &m) == MED_OK; ++n) {
                if (m.part != id) continue;
                for (std::int32_t r = 0; r < m.count && rows.size() < kMostRows; ++r) {
                    Array moved;
                    for (int axis = 0; axis < 3; ++axis) moved.push_back(exact(rounded(m.moves[r * 3 + axis], 1e5f)));
                    rows.push_back(Fields().add("v", m.vertices[r]).add("d", std::move(moved)));
                }
                if (m.count > size32(kMostRows)) out.add("truncated", true);
            }
            return out.add("rows", std::move(rows));
        });
    }

    Reply set(const Value& args) const {
        const std::string given = need_text(args, "name");
        const bool create = flag_or(args, "create", false), remove = flag_or(args, "remove", false);
        const auto name = text_of(args, "rename");
        const auto value = float_of(args, "value"), standard = float_of(args, "default"), low = float_of(args, "min"), high = float_of(args, "max");
        return on([&](MeshDocument& d) -> Reply {
            int k = create ? -1 : need_key(d, given);
            const std::string was = create ? "" : key_at(*d.state(), k).name;
            if (create || remove || name || standard || low || high) {
                edit(d, "Shape Key", [&](MeshDocument::Edit& e) {
                    if (create) {
                        const float from = low.value_or(0), to = high.value_or(1);
                        k = e.check(med_key_add(e.model(), without_blanks(given).c_str(), standard.value_or(std::max(from, std::min(to, 0.f))), from, to, e.change()));
                    }
                    if (name) e.check(med_key_rename(e.model(), k, name->c_str(), e.change()));
                    if (!create && (standard || low || high)) {
                        med_key now{};
                        e.check(med_key_at(e.model(), k, &now));
                        e.check(med_key_limit(e.model(), k, standard.value_or(now.value), low.value_or(now.low), high.value_or(now.high), e.change()));
                    }
                    if (remove) e.check(med_key_remove(e.model(), k, e.change()));
                }, [&] { return std::pair(remove ? "" : was, remove ? "" : key_at(*d.state(), k).name); });
            }
            const auto s = d.state();
            Fields out;
            out.add("ok", true).add("keys", size32(s->keys.size()));
            if (remove) return out;
            const MeshState::Key& key = key_at(*s, k);
            if (value) preview().set(key.name, std::max(key.low, std::min(key.high, *value)));
            return out.add("key", view(d, k));
        });
    }

    Reply capture(const Value& args) const {
        static const std::vector<std::string> kModes{"begin", "mesh", "cancel", "deltas"};
        const std::string mode = lower(without_blanks(need_text(args, "mode")));
        const auto name = text_of(args, "name"), part = text_of(args, "part");
        const auto vertices = ints_of(args, "vertices");
        const auto moves = floats_of(args, "deltas");
        const bool replace = flag_or(args, "replace", false), keep_mesh = flag_or(args, "keep_mesh", false);
        if (std::ranges::find(kModes, mode) == kModes.end()) throw invalid_choice("mode", mode, kModes);
        return on([&](MeshDocument& d) -> Reply {
            if (mode == "begin") {
                if (med_key_begin(d.model()) != MED_OK) throw Refusal(med_last_error());
                return Fields().add("ok", true).add("capturing", true).add("next", "move vertices, then morph_capture {mode:'mesh', name}");
            }
            if (mode == "cancel") {
                med_key_cancel(d.model());
                return Fields().add("ok", true).add("capturing", false);
            }
            if (!name) throw Refusal("name is required");
            if (mode == "mesh") return from_mesh(d, *name, replace, keep_mesh);
            return from_moves(d, *name, part.value_or("null"), vertices.value_or(std::vector<int>()), moves.value_or(std::vector<float>()), replace);
        });
    }

private:
    static std::optional<float> float_of(const Value& args, std::string_view key) {
        const auto n = number_of(args, key);
        return n ? std::optional(static_cast<float>(*n)) : std::nullopt;
    }

    Value view(const MeshDocument& d, int k) const {
        const auto s = d.state();
        const MeshState::Key& key = key_at(*s, k);
        Array parts;
        med_moves m{};
        for (int n = 0; n < key.parts && med_key_moves(d.model(), k, n, &m) == MED_OK; ++n) parts.push_back(part_called(*s, m.part));
        return Fields().add("name", key.name).add("default", exact(key.value)).add("min", exact(key.low)).add("max", exact(key.high))
            .add("value", exact(preview().value(key))).add("vertices", key.rows).add("parts", std::move(parts));
    }

    // The engine puts the vertices back with the key; keep_mesh moves them again, in the same step.
    Reply from_mesh(MeshDocument& d, const std::string& name, bool replace, bool keep_mesh) const {
        struct Moved {
            int part;
            std::vector<float> positions;
        };
        std::vector<Moved> moved;
        const auto geometry = [&](int part) {
            med_geometry g{};
            if (med_part_geometry(d.model(), part, &g) != MED_OK) throw Refusal(med_last_error());
            return g;
        };
        for (int p = 0; p < med_part_count(d.model()); ++p) {
            const med_geometry g = geometry(p);
            moved.push_back({p, {g.positions, g.positions + std::ptrdiff_t{g.vertex_count} * 3}});
        }
        int k = -1;
        edit(d, "Capture Shape Key", [&](MeshDocument::Edit& e) {
            k = e.check(med_key_capture(e.model(), name.c_str(), replace ? 1 : 0, e.change()));
            std::erase_if(moved, [&](const Moved& m) { return std::ranges::equal(m.positions, std::span(geometry(m.part).positions, m.positions.size())); });
            for (const Moved& m : moved) {
                if (!keep_mesh) break;
                const med_geometry now = geometry(m.part);
                const std::span corners(now.indices, static_cast<std::size_t>(now.index_count));
                const std::vector<std::int32_t> indices(corners.begin(), corners.end());
                std::vector<std::int32_t> faces;
                std::vector<float> uvs;
                if (now.triangle_faces) faces.assign(now.triangle_faces, now.triangle_faces + now.triangle_count);
                if (now.uvs) uvs.assign(now.uvs, now.uvs + std::ptrdiff_t{now.vertex_count} * 2);
                med_geometry back = now;
                back.positions = m.positions.data(), back.indices = indices.data();
                back.uvs = now.uvs ? uvs.data() : nullptr, back.triangle_faces = now.triangle_faces ? faces.data() : nullptr;
                e.check(med_part_set_geometry(e.model(), m.part, &back, e.change()));
            }
        }, [] { return std::pair<std::string, std::string>(); });
        return Fields().add("ok", true).add("key", view(d, k)).add("restored_parts", keep_mesh ? 0 : size32(moved.size()));
    }

    Reply from_moves(MeshDocument& d, const std::string& name, const std::string& part, const std::vector<int>& vertices, const std::vector<float>& moves, bool replace) const {
        const auto s = d.state();
        const int p = skinned_part(*s, part);
        if (vertices.empty()) throw Refusal("vertices is required");
        if (moves.size() != vertices.size() * 3) throw Refusal("deltas needs 3 numbers (model-space x,y,z) per vertex");
        need_vertices(*s, p, part, vertices, "list_parts");
        std::vector<std::int32_t> all;
        std::vector<float> each;
        for (const auto& [vertex, given] : same_points(d, p, vertices)) {
            all.push_back(vertex);
            each.insert(each.end(), moves.begin() + static_cast<std::ptrdiff_t>(given * 3), moves.begin() + static_cast<std::ptrdiff_t>(given * 3 + 3));
        }
        int k = find_key(d, name);
        edit(d, "Shape Key Deltas", [&](MeshDocument::Edit& e) {
            const bool there = k >= 0;
            if (!there) k = e.check(med_key_add(e.model(), name.c_str(), 0, 0, 1, e.change()));
            e.check(med_key_set(e.model(), k, p, all.data(), each.data(), nullptr, size32(all.size()), there && !replace ? 1 : 0, e.change()));
        }, [] { return std::pair<std::string, std::string>(); });
        return Fields().add("ok", true).add("key", view(d, k));
    }
};

// ---- Vertex groups -------------------------------------------------------------------------------------------------------------------

class Groups : OnModel {
public:
    using OnModel::OnModel;

    Reply list(const Value& args) const {
        const auto group = text_of(args, "group"), part = text_of(args, "part");
        return on([&](MeshDocument& d) -> Reply {
            const auto s = d.state();
            Fields out;
            if (!group) {
                Array all;
                for (int g = 0; g < size32(s->groups.size()); ++g) all.push_back(view(d, g));
                return out.add("groups", std::move(all));
            }
            const int g = need_group(d, *group);
            out.add("group", view(d, g));
            if (!part) return out;
            const std::string& id = at(*s, skinned_part(*s, *part)).id;
            Array rows;
            each_part(d, g, [&](const med_members& m) {
                if (m.part != id) return;
                for (std::int32_t r = 0; r < m.count && rows.size() < kMostRows; ++r) rows.push_back(Fields().add("v", m.vertices[r]).add("w", exact(rounded(m.weights[r], 10000))));
                if (m.count > size32(kMostRows)) out.add("truncated", true);
            });
            return out.add("rows", std::move(rows));
        });
    }

    Reply set(const Value& args) const {
        const std::string given = need_text(args, "name");
        const bool create = flag_or(args, "create", false), remove = flag_or(args, "remove", false), unassign = flag_or(args, "unassign", false);
        const auto name = text_of(args, "rename"), part = text_of(args, "part");
        const std::vector<int> vertices = ints_of(args, "vertices").value_or(std::vector<int>());
        const auto weight = static_cast<float>(number_of(args, "weight").value_or(1));
        const auto weights = floats_of(args, "weights");
        return on([&](MeshDocument& d) -> Reply {
            int g = create ? -1 : need_group(d, given);
            const std::string was = create ? "" : group_at(*d.state(), g).name;
            const int p = part ? skinned_part(*d.state(), *part) : -1;
            if (!vertices.empty()) {
                if (!part) throw Refusal("part is required with vertices");
                need_vertices(*d.state(), p, *part, vertices, "list_parts");
            }
            if (!unassign && weights && !vertices.empty() && weights->size() != vertices.size()) throw Refusal("weights holds one value per vertex");
            std::vector<std::int32_t> all;
            std::vector<float> each;
            if (!vertices.empty()) {
                for (const PartPoints::Row& row : same_points(d, p, vertices)) {
                    all.push_back(row.vertex);
                    if (weights && !unassign) each.push_back((*weights)[row.given]);
                }
            }
            const bool takes_out = unassign && part;
            int rows = 0;
            if (create || remove || name || takes_out || !vertices.empty()) {
                edit(d, "Vertex Group", [&](MeshDocument::Edit& e) {
                    if (create) g = e.check(med_group_add(e.model(), without_blanks(given).c_str(), e.change()));
                    if (name) e.check(med_group_rename(e.model(), g, name->c_str(), e.change()));
                    const std::int32_t n = size32(all.size());
                    if (takes_out) {
                        rows = e.check(med_group_unassign(e.model(), g, p, all.empty() ? nullptr : all.data(), n, e.change()));
                    } else if (n > 0) {
                        rows = e.check(med_group_assign(e.model(), g, p, all.data(), weights ? each.data() : nullptr, weight, n, e.change()));
                    }
                    if (remove) e.check(med_group_remove(e.model(), g, e.change()));
                }, [&] { return std::pair(remove ? "" : was, remove ? "" : group_at(*d.state(), g).name); });
            }
            Fields out;
            out.add("ok", true).add("groups", size32(d.state()->groups.size()));
            if (rows > 0) out.add(unassign ? "removed" : "assigned", rows);
            if (!remove) out.add("group", view(d, g));
            return out;
        });
    }

private:
    template <typename F>
    static void each_part(const MeshDocument& d, int g, F&& f) {
        med_group group{};
        med_members m{};
        if (med_group_at(d.model(), g, &group) != MED_OK) return;
        for (int n = 0; n < group.parts && med_group_members(d.model(), g, n, &m) == MED_OK; ++n) f(m);
    }

    Value view(const MeshDocument& d, int g) const {
        const auto s = d.state();
        const MeshState::Group& group = group_at(*s, g);
        Value parts{Object{}};
        each_part(d, g, [&](const med_members& m) {  // parts of the same name count as one
            const std::string name = part_called(*s, m.part);
            parts.set(name, Value(static_cast<int>(parts[name].as_integer(0)) + m.count));
        });
        Fields out;
        out.add("name", group.name).add("vertices", group.rows).add("parts", std::move(parts));
        if (preview().hides(group.name)) out.add("hidden", true);
        return out;
    }
};

}  // namespace

void handle_shape_keys(ToolGroup& g, const Services& s) {
    const Keys k(s);
    g.handle("morph_list", [k](const Value& a) { return k.list(a); });
    g.handle("morph_set", [k](const Value& a) { return k.set(a); });
    g.handle("morph_capture", [k](const Value& a) { return k.capture(a); });
}

void handle_vertex_groups(ToolGroup& g, const Services& s) {
    const Groups v(s);
    g.handle("vgroup_list", [v](const Value& a) { return v.list(a); });
    g.handle("vgroup_set", [v](const Value& a) { return v.set(a); });
}

}  // namespace mason::editor::agent
