// model_describe and model_check_winding: what the open model looks like, for somebody who cannot see it.
#include "agent/args.hpp"
#include "agent/json_text.hpp"
#include "agent/model_desk.hpp"
#include "agent/model_parts.hpp"
#include "agent/pixel_text.hpp"
#include "agent/services.hpp"
#include "agent/winding_report.hpp"
#include "model/face_texture.hpp"
#include "paint/texture_document.hpp"

#include <algorithm>
#include <limits>

namespace mason::editor::agent {

namespace {

using Point = std::array<float, 3>;
using cenda::omformat::RgbaImage;
constexpr int kPage = 24, kMostFaces = 96;
constexpr int kMostPictures = 8;  // a grid of characters for each face is a lot to read

struct Shape {
    std::string id, name, parent;
    bool visible = true;
    int vertices = 0, triangles = 0;
    Polygons polygons;
};

template <typename T>
std::span<const T> array_of(med_model* m, std::int32_t which) {
    const void* data = nullptr;
    const std::int64_t n = med_array(m, which, &data);
    return n > 0 ? std::span(static_cast<const T*>(data), static_cast<std::size_t>(n)) : std::span<const T>();
}

// The corners of each face, by its id.
std::map<int, std::vector<Point>> loops_of(med_model* m) {
    const auto ids = array_of<std::int32_t>(m, MED_FACE_IDS), from = array_of<std::int32_t>(m, MED_LOOP_OFFSETS), corners = array_of<std::int32_t>(m, MED_LOOP_VERTICES);
    const auto xyz = array_of<float>(m, MED_POSITIONS);
    std::map<int, std::vector<Point>> out;
    for (std::size_t f = 0; f < ids.size(); ++f) {
        auto& loop = out[ids[f]];
        for (const std::int32_t v : corners.subspan(static_cast<std::size_t>(from[f]), static_cast<std::size_t>(from[f + 1] - from[f]))) {
            const auto at = xyz.subspan(static_cast<std::size_t>(v) * 3, 3);
            loop.push_back({at[0], at[1], at[2]});
        }
    }
    return out;
}

struct Page {
    std::vector<int> faces;  // empty: all
    int from = 0, most = kPage;
    bool pictures = false;
    PixelTextOptions options;
};

class Inspection {
public:
    explicit Inspection(const Services& s) : main_(s.main), desk_(s.models) {}

    Reply winding(const Value& args) const {
        const auto part = text_of(args, "part");
        return main_.run([&]() -> Reply {
            const auto d = need_model(desk_);
            std::vector<WindingReport> reports;
            for (Shape& s : shapes(*d, part)) reports.push_back(std::move(s.polygons.winding));
            return winding_json(reports);
        });
    }

    Reply describe(const Value& args) const {
        const std::vector<std::string> levels{"summary", "parts", "faces"};
        const auto given = text_of(args, "detail");
        const std::string level = given ? lower(stripped(*given)) : "summary";
        const auto part = text_of(args, "part");
        Page page;
        page.faces = ints_of(args, "face_ids").value_or(std::vector<int>());
        page.from = int_or(args, "offset", 0);
        const int limit = int_or(args, "limit", 0);
        page.pictures = flag_or(args, "texture", false);
        ints_of(args, "rect");
        page.options = PixelTextOptions::of(args);
        if (!std::ranges::contains(levels, level)) throw invalid_choice("detail", *given, levels);
        return main_.run([&]() -> Reply {
            const auto d = need_model(desk_);
            const std::vector<Shape> all = shapes(*d, part);
            Fields out;
            out.add("model", d->file().name).add("dirty", d->unsaved());
            totals(all, out);
            if (level == "summary") return out;
            Array rows;
            for (const Shape& s : all) {
                Fields row;
                row.add("part", s.name).add("id", s.id).unless_empty("parent", s.parent).add("visible", s.visible);
                rows.push_back(row.add("faces", faces_in(s)).add("windingStatus", s.polygons.winding.status()));
            }
            out.add("parts", std::move(rows));
            if (level == "parts") return out;
            page.most = limit <= 0 ? kPage : std::min(limit, kMostFaces);
            if (page.pictures) {
                const bool few = (!page.faces.empty() && page.faces.size() <= std::size_t{kMostPictures}) || page.most <= kMostPictures;
                if (!few) throw Refusal("texture:true is heavy — pass face_ids (<= 8) or limit <= 8");
                page.most = std::min(page.most, kMostPictures);
            }
            add_faces(*d, all, page, args, out);
            return out;
        });
    }

private:
    static int faces_in(const Shape& s) { return static_cast<int>(array_of<std::int32_t>(s.polygons.mesh.get(), MED_FACE_IDS).size()); }

    static std::vector<Shape> shapes(const MeshDocument& d, const std::optional<std::string>& only) {
        const auto state = d.state();
        std::vector<std::string> names;
        std::vector<std::size_t> wanted;
        for (std::size_t i = 0; i < state->parts.size(); ++i) {
            const MeshState::Part& s = state->parts[i];
            names.push_back(s.name);
            if (!only || (wanted.empty() && (lower(s.name) == lower(*only) || lower(s.id) == lower(*only)))) wanted.push_back(i);
        }
        if (only && wanted.empty()) throw unknown_entity("part", *only, names, "list_parts");
        std::vector<Shape> out;
        for (const std::size_t i : wanted) {
            const PartMesh p = part_mesh(d.model(), i);
            const MeshState::Part& s = state->parts[i];
            out.push_back({s.id, s.name, s.parent, s.visible, p.geometry.vertex_count, p.geometry.index_count / 3,
                           polygons_of(s.name, {p.positions(), p.uvs(), p.indices(), p.triangle_faces()})});
        }
        return out;
    }

    static void totals(const std::vector<Shape>& all, Fields& out) {
        constexpr float far = std::numeric_limits<float>::infinity();
        Point low{far, far, far}, high{-far, -far, -far};
        int vertices = 0, triangles = 0, faces = 0;
        for (const Shape& s : all) {
            vertices += s.vertices, triangles += s.triangles, faces += faces_in(s);
            const auto xyz = array_of<float>(s.polygons.mesh.get(), MED_POSITIONS);
            for (std::size_t i = 0; i < xyz.size(); ++i) low[i % 3] = std::min(low[i % 3], xyz[i]), high[i % 3] = std::max(high[i % 3], xyz[i]);
        }
        out.add("totals", Object{{"parts", static_cast<int>(all.size())}, {"vertices", vertices}, {"triangles", triangles}, {"faces", faces}});
        if (low[0] != far) out.add("bboxMin", round3(low)).add("bboxMax", round3(high));
    }

    static void add_faces(const MeshDocument& d, const std::vector<Shape>& all, const Page& page, const Value& args, Fields& out) {
        Array rows;
        int total = 0;
        for (const Shape& s : all) {
            for (const auto& [face, loop] : loops_of(s.polygons.mesh.get())) {
                if (!page.faces.empty() && !std::ranges::contains(page.faces, face)) continue;
                ++total;
                if (total <= page.from || rows.size() >= static_cast<std::size_t>(page.most)) continue;
                Fields row;
                row.add("faceId", face).add("part", s.name);
                add_shape(s, face, loop, row);
                add_texture(d, face, page, args, row);
                rows.push_back(row);
            }
        }
        const bool more = page.from + static_cast<int>(rows.size()) < total;
        out.add("faces", std::move(rows)).add("total", total).add("truncated", more);
    }

    static void add_shape(const Shape& s, int face, const std::vector<Point>& loop, Fields& row) {
        Array corners;
        Point middle{};
        for (const Point& p : loop) {
            corners.push_back(Array{round4(p[0]), round4(p[1]), round4(p[2])});
            for (std::size_t i = 0; i < 3; ++i) middle[i] += p[i];
        }
        const float share = 1.0f / static_cast<float>(loop.size());
        for (float& n : middle) n *= share;
        row.add("loop", std::move(corners)).add("centroid", round3(middle));
        const WindingReport::Face* const w = s.polygons.winding.find(face);
        if (!w) return;
        row.add("normal", round3(w->normal)).add("area", round4(w->area)).add("planar", !w->bent);
        row.add("orientation", orientation_name(w->orientation)).add("orientationMethod", method_name(w->method));
        if (w->degenerate) row.add("degenerate", true);
        if (w->broken) row.add("contractViolation", true);
    }

    // Java looks the number the face has in its part up among those of the model: right for the first part, and another one's texture for the others.
    static void add_texture(const MeshDocument& d, int face, const Page& page, const Value& args, Fields& row) {
        const auto slots = d.derived<std::int32_t>(CO_MESH_A_FACE_SLOTS);
        if (static_cast<std::size_t>(face) >= slots.size() || slots[static_cast<std::size_t>(face)] < 0) return;
        const auto mapping = mapping_at(d.model(), face);
        if (!mapping) {
            row.add("materialId", 0).add("materialName", "Default (no per-face mapping)").add("textureSize", "0x0");
            row.add("uvRegion", Array{0, 0, 1, 1}).add("uvRotation", 0);
            return;
        }
        const co_face_mapping& m = mapping->map;
        const auto material = material_at(d.model(), m.material_id);
        const std::shared_ptr<const RgbaImage> picture = picture_of(d, material);
        const int width = picture ? picture->width : 0, height = picture ? picture->height : 0;
        row.add("materialId", m.material_id);
        if (material) row.add("materialName", material->name);
        row.add("textureSize", std::to_string(width) + "x" + std::to_string(height));
        row.add("uvRegion", Array{exact(m.u0), exact(m.v0), exact(m.u1), exact(m.v1)}).add("uvRotation", m.uv_rotation_degrees);
        if (!page.pictures) return;
        try {
            if (!picture) throw Refusal("Material " + std::to_string(m.material_id) + " has no GPU texture");
            row.add("texture", describe_pixels(paint::pixels_of(*picture), pixel_rect(args, width, height, "texture"), page.options));
        } catch (const std::exception& e) {
            row.add("textureError", e.what());
        }
    }

    // One that is only a colour is drawn as a white pixel in it. Null: it has none.
    static std::shared_ptr<const RgbaImage> picture_of(const MeshDocument& d, const std::optional<MaterialRecord>& material) {
        if (!material) return nullptr;
        const auto& all = d.file().pictures;
        if (const auto at = all.find(material->id); at != all.end() && at->second) return {at->second, &at->second->image};
        return material->base ? std::make_shared<const RgbaImage>(RgbaImage{1, 1, {255, 255, 255, 255}}) : nullptr;
    }

    MainThread& main_;
    ModelDesk* desk_;
};

}  // namespace

ToolGroup inspection_tools(const Services& s) {
    ToolGroup g = contract_group("core.inspection");
    const Inspection i(s);
    g.handle("model_describe", [i](const Value& a) { return i.describe(a); });
    g.handle("model_check_winding", [i](const Value& a) { return i.winding(a); });
    return g;
}

}  // namespace mason::editor::agent
