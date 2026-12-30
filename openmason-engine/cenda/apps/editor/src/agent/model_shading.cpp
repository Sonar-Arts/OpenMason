#include "agent/model_shading.hpp"

#include "agent/args.hpp"
#include "agent/json_text.hpp"
#include "agent/model_desk.hpp"
#include "agent/model_parts.hpp"

#include <algorithm>
#include <bit>
#include <limits>

namespace mason::editor::agent {

namespace {

using Ends = std::array<int, 2>;

// Nothing when none are given.
std::vector<Ends> edges_given(const Value& args) {
    const Value& given = args["edges"];
    if (given.is_null()) return {};
    if (!given.array()) throw Refusal("edges must be [[a, b], ...]");
    const auto whole = [](const Value& v) {
        return v.is_integer() && v.as_integer(0) >= std::numeric_limits<int>::min() && v.as_integer(0) <= std::numeric_limits<int>::max();
    };
    std::vector<Ends> out;
    for (const Value& e : *given.array()) {
        const Array* const pair = e.array();
        if (!pair || pair->size() != 2 || !whole((*pair)[0]) || !whole((*pair)[1])) {
            throw Refusal("edges[" + std::to_string(out.size()) + "] must be [a, b] (integers)");
        }
        out.push_back({static_cast<int>((*pair)[0].as_integer(0)), static_cast<int>((*pair)[1].as_integer(0))});
    }
    return out;
}

// Six numbers each, where they are in the model.
std::vector<float> placed(med_model* m, const PartMesh& p, const std::vector<Ends>& edges) {
    float world[16];
    if (med_part_world(m, p.place, world) < 0) throw std::runtime_error(med_last_error());
    const auto xyz = p.positions();
    std::vector<float> out;
    for (std::size_t i = 0; i < edges.size(); ++i) {
        if (edges[i][0] == edges[i][1]) throw Refusal("edges[" + std::to_string(i) + "] must be two different vertices");
    }
    for (const Ends& e : edges) {
        for (const int v : e) {
            if (v < 0 || v >= p.geometry.vertex_count) {
                throw Refusal("vertex " + std::to_string(v) + " out of range (part has " + std::to_string(p.geometry.vertex_count) + " vertices)");
            }
            const auto at = xyz.subspan(static_cast<std::size_t>(v) * 3, 3);
            for (std::size_t i = 0; i < 3; ++i) out.push_back(world[i] * at[0] + (world[4 + i] * at[1] + (world[8 + i] * at[2] + world[12 + i])));
        }
    }
    return out;
}

class Shading {
public:
    explicit Shading(const Services& s) : main_(s.main), desk_(s.models) {}

    Reply set(const Value& args) const {
        const auto part = text_of(args, "part");
        const auto faces = ints_of(args, "faces");
        const std::string given = need_text(args, "mode");
        const auto angle = number_of(args, "angle");
        const std::vector<std::string> modes{"smooth", "flat", "auto", "clear_custom"};
        const std::string mode = lower(stripped(given));
        if (!std::ranges::contains(modes, mode)) throw invalid_choice("mode", given, modes);
        const float degrees = static_cast<float>(angle.value_or(0));
        if (mode == "auto" && (!(degrees > 0) || degrees > 180)) throw Refusal("auto needs angle in (0, 180] degrees");
        if (faces && !part) throw Refusal("faces are part-local: give the part too");
        return run(part, "Shading: " + mode, [&](MeshDocument::Edit& e, const std::optional<PartMesh>& p) {
            const std::int32_t* const parts = p ? &p->place : nullptr;
            const std::int32_t part_count = p ? 1 : 0;
            std::vector<std::int32_t> own;
            if (faces) own = in_model(*p, *faces);
            const std::int32_t none = 0;
            // An empty list means no face, and none at all every one.
            const std::int32_t* const ids = !faces ? nullptr : own.empty() ? &none : own.data();
            const auto count = static_cast<std::int32_t>(own.size());
            if (mode == "auto") e.check(med_shade_auto(e.model(), parts, part_count, ids, count, degrees, e.change()));
            else if (mode == "clear_custom") e.check(med_clear_custom_normals(e.model(), parts, part_count, ids, count, e.change()));
            else if (faces) e.check(med_shade_faces(e.model(), ids, count, mode == "smooth" ? 1 : 0, e.change()));
            else e.check(med_shade_parts(e.model(), parts, part_count, mode == "smooth" ? 1 : 0, e.change()));
        });
    }

    Reply sharp(const Value& args) const {
        const auto part = text_of(args, "part");
        const std::vector<Ends> edges = edges_given(args);
        const bool on = flag_or(args, "sharp", true);
        if (edges.empty() && on) throw Refusal("edges required to mark sharp: [[a, b], ...] part-local vertices");
        if (!edges.empty() && !part) throw Refusal("edge vertices are part-local: give the part too");
        return run(part, on ? "Mark Sharp" : "Clear Sharp", [&](MeshDocument::Edit& e, const std::optional<PartMesh>& p) {
            const std::int32_t* const parts = p ? &p->place : nullptr;
            const std::int32_t part_count = p ? 1 : 0;
            if (edges.empty()) {
                e.check(med_clear_sharp(e.model(), parts, part_count, e.change()));
                return;
            }
            const std::vector<float> at = placed(e.model(), *p, edges);
            e.check(med_mark_sharp(e.model(), parts, part_count, at.data(), static_cast<std::int32_t>(edges.size()), on ? 1 : 0, e.change()));
        });
    }

    Reply get(const Value& args) const {
        const auto part = text_of(args, "part");
        return main_.run([&]() -> Reply {
            const auto d = need_model(desk_);
            return summary(*d, part ? std::optional(part_named(*d->state(), *part)) : std::nullopt);
        });
    }

private:
    static std::vector<std::int32_t> in_model(const PartMesh& p, const std::vector<int>& faces) {
        std::vector<std::int32_t> out;
        for (const int f : faces) {
            if (f < 0 || f >= p.part.face_count) {
                throw Refusal("face " + std::to_string(f) + " out of range (part has " + std::to_string(p.part.face_count) + " faces)");
            }
            out.push_back(p.part.face_start + f);
        }
        return out;
    }

    template <typename What>
    Reply run(const std::optional<std::string>& part, const std::string& label, What&& what) const {
        return main_.run([&]() -> Reply {
            const auto d = need_model(desk_);
            const auto place = part ? std::optional(part_named(*d->state(), *part)) : std::nullopt;
            d->edit(label, [&](MeshDocument::Edit& e) { what(e, place ? std::optional(part_mesh(e.model(), *place)) : std::nullopt); });
            return summary(*d, place);
        });
    }

    static Reply summary(const MeshDocument& d, std::optional<std::size_t> only) {
        med_model* const m = d.model();
        std::vector<med_shading_info> all(static_cast<std::size_t>(std::max(0, med_shading_summary(m, nullptr, 0))));
        med_shading_summary(m, all.data(), static_cast<std::int32_t>(all.size()));
        const auto s = d.state();
        Array rows;
        for (const med_shading_info& i : all) {
            if (only && i.part != static_cast<std::int32_t>(*only)) continue;
            const std::string key = i.key ? i.key : "";
            Fields row;
            row.add("part", i.part >= 0 ? s->parts[static_cast<std::size_t>(i.part)].name : key.empty() ? "(no part)" : key);
            row.add("faces", i.faces).add("smooth_faces", i.smooth_faces).add("sharp_edges", i.sharp_edges).add("custom_normals", i.custom_normals);
            if (i.auto_smooth > 0) row.add("auto_smooth", exact(i.auto_smooth));
            if (only && i.smooth_faces > 0 && i.smooth_faces < i.faces) row.add("smooth_face_ids", smooth_faces(med_part_shading(m, i.part)));
            rows.push_back(row);
        }
        return Object{{"parts", std::move(rows)}};
    }

    static Array smooth_faces(const co_shading* shading) {
        constexpr std::size_t kMost = 500;  // and the rest of 32
        Array out;
        const std::uint32_t* words = nullptr;
        const std::int64_t count = shading ? co_shading_smooth_words(shading, &words) : 0;
        for (std::int64_t w = 0; w < count && out.size() < kMost; ++w) {
            for (std::uint32_t left = words[w]; left != 0; left &= left - 1) out.push_back(static_cast<int>(w * 32 + std::countr_zero(left)));
        }
        return out;
    }

    MainThread& main_;
    ModelDesk* desk_;
};

}  // namespace

void handle_shading(ToolGroup& group, const Services& services) {
    const Shading s(services);
    group.handle("shading_set", [s](const Value& a) { return s.set(a); });
    group.handle("shading_sharp", [s](const Value& a) { return s.sharp(a); });
    group.handle("shading_get", [s](const Value& a) { return s.get(a); });
}

}  // namespace mason::editor::agent
