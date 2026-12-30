#include "agent/skin_shapes.hpp"

#include "agent/args.hpp"
#include "agent/json_text.hpp"
#include "agent/model_parts.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace mason::editor::agent {

int skinned_part(const MeshState& s, std::string_view given) {
    if (const int place = find_part(s, given); place >= 0) return place;
    const auto named = std::ranges::find_if(s.parts, [&](const MeshState::Part& p) { return lower(p.name) == lower(given); });
    if (named != s.parts.end()) return static_cast<int>(named - s.parts.begin());
    std::vector<std::string> known;
    for (const MeshState::Part& p : s.parts) known.push_back(p.name);
    throw unknown_entity("part", given, known, "list_parts");
}

std::string part_called(const MeshState& s, std::string_view id) {
    const int place = s.part(id);
    return place >= 0 ? s.parts[static_cast<std::size_t>(place)].name : std::string(id);
}

void need_vertices(const MeshState& s, int part, std::string_view given, const std::vector<int>& vertices, std::string_view list_tool) {
    const int n = s.parts[static_cast<std::size_t>(part)].vertices;
    for (const int v : vertices) {
        if (v < 0 || v >= n) throw out_of_range("vertex", v, 0, n - 1, "part '" + std::string(given) + "'", list_tool);
    }
}

std::string without_blanks(std::string_view s) {
    const auto blank = [](char c) { return static_cast<unsigned char>(c) <= ' '; };
    while (!s.empty() && blank(s.front())) s.remove_prefix(1);
    while (!s.empty() && blank(s.back())) s.remove_suffix(1);
    return std::string(s);
}

float rounded(float number, float steps) {
    if (std::isnan(number)) return 0;
    const double whole = std::floor(static_cast<double>(number * steps) + 0.5);
    return static_cast<float>(std::clamp<double>(whole, std::numeric_limits<int>::min(), std::numeric_limits<int>::max())) / steps;
}

namespace {

const MeshState::Part& at(const MeshState& s, int part) { return s.parts[static_cast<std::size_t>(part)]; }

// A bone's name wins over a part's. What is gone is called by its id: weights on it stay until the model is written.
std::string joint_called(const MeshState& s, std::string_view id) {
    const int bone = s.bone(id);
    return bone >= 0 ? s.bones[static_cast<std::size_t>(bone)].name : part_called(s, id);
}

// The id of a bone or a part: by it, then by name, then by name in any case; bones first. Throws Refusal.
std::string joint_named(const MeshState& s, std::string_view given) {
    if (s.part(given) >= 0 || s.bone(given) >= 0) return std::string(given);
    for (const bool any_case : {false, true}) {
        const auto same = [&](const auto& x) { return any_case ? lower(x.name) == lower(given) : x.name == given; };
        if (const auto b = std::ranges::find_if(s.bones, same); b != s.bones.end()) return b->id;
        if (const auto p = std::ranges::find_if(s.parts, same); p != s.parts.end()) return p->id;
    }
    std::vector<std::string> known;
    for (const auto& p : s.parts) known.push_back(p.name);
    for (const auto& b : s.bones) known.push_back(b.name);
    throw unknown_entity("joint", given, known, "bone_list");
}

// The given parts, or all that have vertices.
Places parts_named(const MeshState& s, const std::vector<std::string>& given) {
    Places out;
    for (const std::string& name : given) out.push_back(skinned_part(s, name));
    for (int i = 0; given.empty() && i < static_cast<int>(s.parts.size()); ++i) {
        if (at(s, i).vertices > 0) out.push_back(i);
    }
    return out;
}

struct Influences {
    std::vector<const char*> joints;  // ids
    std::vector<float> weights;
};

Influences influences(const MeshDocument& d, int part, int vertex) {
    Influences out;
    const auto read = [&] { return med_weights_at(d.model(), part, vertex, out.joints.data(), out.weights.data(), static_cast<std::int32_t>(out.joints.size())); };
    const auto n = static_cast<std::size_t>(std::max(0, read()));
    out.joints.resize(n), out.weights.resize(n);
    if (n > 0) read();
    return out;
}

Value row(const MeshDocument& d, const MeshState& s, int part, int vertex) {
    const Influences found = influences(d, part, vertex);
    Fields out;
    out.add("v", vertex);
    if (found.joints.empty()) return out.add("follows_part", true);
    Array joints, weights;
    for (const char* const id : found.joints) joints.push_back(joint_called(s, id));
    for (const float w : found.weights) weights.push_back(exact(rounded(w, 10000)));
    return out.add("joints", std::move(joints)).add("weights", std::move(weights));
}

// One of `entries`.
struct Entry {
    int vertex = 0;
    std::vector<std::string> joints;
    std::vector<float> weights;
};

std::vector<Entry> entries_of(const Value& args) {
    const Array* const all = args["entries"].array();
    if (!all || all->empty()) throw Refusal("entries must be a non-empty array of {vertex, joints, weights}");
    std::vector<Entry> out;
    for (const Value& e : *all) {
        const auto vertex = int_of(e, "vertex");
        if (!vertex) throw Refusal("entries[" + std::to_string(out.size()) + "] needs an integer vertex");
        out.push_back({*vertex, texts_of(e, "joints"), floats_of(e, "weights").value_or(std::vector<float>())});
    }
    return out;
}

int axis_of(const std::string& given) {
    static const std::vector<std::string> kAxes{"x", "y", "z"};
    const auto found = std::ranges::find(kAxes, lower(without_blanks(given)));
    if (found == kAxes.end()) throw invalid_choice("axis", given, kAxes);
    return static_cast<int>(found - kAxes.begin());
}

class Weights {
public:
    explicit Weights(const Services& s) : main_(s.main), desk_(s.models) {}

    Reply info() const {
        return on([](MeshDocument& d, const MeshState& s) -> Reply {
            Array parts;
            int total = 0;
            for (const int p : parts_named(s, {})) {
                const MeshState::Part& part = at(s, p);
                total += part.weighted;
                Fields one;
                one.add("part", part.name).add("verts", part.vertices).add("weighted", part.weighted);
                if (part.weighted > 0) one.add("joints", joints_of(d, s, p));
                parts.push_back(one);
            }
            return Fields().add("weighted", total).add("bones", static_cast<int>(s.bones.size())).add("parts", std::move(parts));
        });
    }

    Reply get(const Value& args) const {
        const std::string given = need_text(args, "part");
        const auto vertices = ints_of(args, "vertices");
        return on([&](MeshDocument& d, const MeshState& s) -> Reply {
            const int p = skinned_part(s, given);
            const MeshState::Part& part = at(s, p);
            Array rows;
            bool more = false;
            if (vertices && !vertices->empty()) {
                need_vertices(s, p, given, *vertices, "skin_info");
                for (const int v : *vertices) rows.push_back(row(d, s, p, v));
            } else {
                more = part.weighted > static_cast<int>(kMostRows);
                for (int v = 0, left = part.weighted; v < part.vertices && left > 0 && rows.size() < kMostRows; ++v) {
                    if (med_weights_at(d.model(), p, v, nullptr, nullptr, 0) > 0) rows.push_back(row(d, s, p, v)), --left;
                }
            }
            Fields out;
            out.add("part", part.name).add("verts", part.vertices).add("weighted", part.weighted).add("vertices", std::move(rows));
            if (more) out.add("truncated", true);
            return out;
        });
    }

    Reply set(const Value& args) const {
        const std::string given = need_text(args, "part");
        std::vector<Entry> entries = entries_of(args);
        return on([&](MeshDocument& d, const MeshState& s) -> Reply {
            const int p = skinned_part(s, given);
            for (Entry& e : entries) {
                need_vertices(s, p, given, {e.vertex}, "skin_info");
                if (e.joints.size() != e.weights.size()) throw Refusal("vertex " + std::to_string(e.vertex) + ": joints and weights differ in length");
                for (std::string& j : e.joints) j = joint_named(s, j);
            }
            std::vector<std::int32_t> vertices;
            for (const Entry& e : entries) vertices.push_back(e.vertex);
            const auto rows = PartPoints(d.model(), part_mesh(d.model(), static_cast<std::size_t>(p)).part).with_same_point(vertices);
            d.edit("Set Weights", [&](MeshDocument::Edit& edit) {
                for (const PartPoints::Row& row : rows) {
                    const Entry& e = entries[row.given];
                    std::vector<const char*> joints;
                    for (const std::string& j : e.joints) joints.push_back(j.c_str());
                    edit.check(med_weights_set(edit.model(), p, row.vertex, joints.data(), e.weights.data(), static_cast<std::int32_t>(joints.size()), edit.change()));
                }
            });
            return Fields().add("ok", true).add("part", at(s, p).name).add("vertices", static_cast<int>(rows.size())).add("weighted", at(*d.state(), p).weighted);
        });
    }

    Reply bind(const Value& args) const {
        const auto parts = texts_of(args, "parts"), bones = texts_of(args, "bones");
        const auto falloff = static_cast<float>(number_of(args, "falloff").value_or(2)), min_weight = static_cast<float>(number_of(args, "min_weight").value_or(0.05));
        const bool rigid = flag_or(args, "rigid", false);
        const int most = std::max(0, int_or(args, "max_influences", 0));
        return on([&](MeshDocument& d, const MeshState& s) -> Reply {
            const Places of = parts_named(s, parts);
            Places to;
            for (const std::string& given : bones) {
                to.push_back(s.bone(joint_named(s, given)));
                if (to.back() < 0) throw Refusal("'" + given + "' is a part, not a bone");
            }
            const int written = bind_weights(d, of, to, rigid ? 0 : falloff, min_weight, most);
            return Fields().add("ok", true).add("parts", static_cast<int>(of.size())).add("vertices", written);
        });
    }

    Reply normalize(const Value& args) const {
        return each(texts_of(args, "parts"), "weighted", [](MeshDocument& d, const Places& p) { return normalize_weights(d, p); });
    }
    Reply prune(const Value& args) const {
        const auto below = static_cast<float>(need_number(args, "min_weight"));
        return each(texts_of(args, "parts"), "removed", [&](MeshDocument& d, const Places& p) { return prune_weights(d, p, below); });
    }
    Reply clear(const Value& args) const {
        const auto part = text_of(args, "part");
        return each(part ? std::vector{*part} : std::vector<std::string>(), "cleared", [](MeshDocument& d, const Places& p) { return clear_weights(d, p); });
    }
    Reply mirror(const Value& args) const {
        const std::string given = need_text(args, "axis");
        const int sign = need_int(args, "source_sign");
        const auto tolerance = static_cast<float>(number_of(args, "tolerance").value_or(0.01));
        const auto parts = texts_of(args, "parts");
        const int axis = axis_of(given);
        if (sign != 1 && sign != -1) throw Refusal("source_sign must be 1 or -1");
        return each(parts, "written", [&](MeshDocument& d, const Places& p) { return mirror_weights(d, p, axis, sign, tolerance); });
    }

    Reply paint(const Value& args) const {
        static const std::vector<std::string> kModes{"add", "subtract", "replace", "smooth"};
        static constexpr std::array kAs{CR_PAINT_ADD, CR_PAINT_SUBTRACT, CR_PAINT_REPLACE, CR_PAINT_SMOOTH};
        const auto part = text_of(args, "part");
        const auto center = floats_of(args, "center");
        const auto radius = static_cast<float>(need_number(args, "radius"));
        const std::string joint = need_text(args, "joint"), mode = lower(without_blanks(need_text(args, "mode")));
        const auto strength = static_cast<float>(need_number(args, "strength"));
        const auto how = std::ranges::find(kModes, mode);
        if (how == kModes.end()) throw invalid_choice("mode", mode, kModes);
        if (!center || center->size() != 3) throw Refusal("center must be [x,y,z]");
        if (!(radius > 0)) throw Refusal("radius must be > 0");
        return on([&](MeshDocument& d, const MeshState& s) -> Reply {
            const std::string id = joint_named(s, joint);
            const Places parts = parts_named(s, part ? std::vector{*part} : std::vector<std::string>());
            int changed = 0;
            d.edit("Paint Weights", [&](MeshDocument::Edit& e) {
                changed = e.check(med_weights_paint(e.model(), parts.data(), static_cast<std::int32_t>(parts.size()), center->data(), radius, id.c_str(),
                                                    kAs[static_cast<std::size_t>(how - kModes.begin())], std::clamp(strength, 0.f, 1.f), e.change()));
            });
            return Fields().add("ok", true).add("changed", changed);
        });
    }

private:
    // In the order the vertices first name them.
    static Array joints_of(const MeshDocument& d, const MeshState& s, int part) {
        std::vector<std::string> ids;
        for (int v = 0; v < at(s, part).vertices; ++v) {
            for (const char* const id : influences(d, part, v).joints) {
                if (std::ranges::find(ids, id) == ids.end()) ids.emplace_back(id);
            }
        }
        Array out;
        for (const std::string& id : ids) out.push_back(joint_called(s, id));
        return out;
    }

    template <typename F>
    Reply on(F&& what) const {
        return main_.run([&]() -> Reply {
            const auto d = need_model(desk_);
            return what(*d, *d->state());
        });
    }
    // how(document, parts) returns what `count` says.
    template <typename F>
    Reply each(const std::vector<std::string>& given, std::string_view count, F&& how) const {
        return on([&](MeshDocument& d, const MeshState& s) -> Reply {
            const Places parts = parts_named(s, given);
            const int n = how(d, parts);
            return Fields().add("ok", true).add("parts", static_cast<int>(parts.size())).add(count, n);
        });
    }

    MainThread& main_;
    ModelDesk* desk_;
};

}  // namespace

ToolGroup skin_tools(const Services& s) {
    ToolGroup g = contract_group("core.skin");
    const Weights w(s);
    g.handle("skin_info", [w](const Value&) { return w.info(); });
    g.handle("skin_get_weights", [w](const Value& a) { return w.get(a); });
    g.handle("skin_set_weights", [w](const Value& a) { return w.set(a); });
    g.handle("skin_auto_weights", [w](const Value& a) { return w.bind(a); });
    g.handle("skin_normalize", [w](const Value& a) { return w.normalize(a); });
    g.handle("skin_prune", [w](const Value& a) { return w.prune(a); });
    g.handle("skin_mirror", [w](const Value& a) { return w.mirror(a); });
    g.handle("skin_clear", [w](const Value& a) { return w.clear(a); });
    g.handle("skin_paint", [w](const Value& a) { return w.paint(a); });
    handle_shape_keys(g, s);
    handle_vertex_groups(g, s);
    return g;
}

}  // namespace mason::editor::agent
