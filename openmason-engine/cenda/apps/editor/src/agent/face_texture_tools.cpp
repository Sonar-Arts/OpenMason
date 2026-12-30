#include "agent/args.hpp"
#include "agent/json_text.hpp"  // exact
#include "agent/model_desk.hpp"
#include "agent/pixel_text.hpp"
#include "agent/services.hpp"
#include "agent/texture_desk.hpp"
#include "model/face_texture.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <map>

namespace mason::editor::agent {

using paint::Box;
using paint::Color;
using paint::Pixels;

namespace {

constexpr int kMostSide = 1024;

// "+X", "-Z", ..: where a face looks.
std::string direction(const std::array<float, 3>& n) {
    const float x = std::abs(n[0]), y = std::abs(n[1]), z = std::abs(n[2]), most = std::max({x, y, z});
    if (most < 0.9f) return "OBLIQUE";
    if (most == x) return n[0] > 0 ? "+X" : "-X";
    if (most == y) return n[1] > 0 ? "+Y" : "-Y";
    return n[2] > 0 ? "+Z" : "-Z";
}

// Of its first three corners.
std::array<float, 3> normal(const std::vector<float>& p) {
    if (p.size() < 9) return {};
    const float ax = p[3] - p[0], ay = p[4] - p[1], az = p[5] - p[2], bx = p[6] - p[0], by = p[7] - p[1], bz = p[8] - p[2];
    const std::array n{ay * bz - az * by, az * bx - ax * bz, ax * by - ay * bx};
    const auto length = static_cast<float>(std::sqrt(static_cast<double>(n[0] * n[0] + n[1] * n[1] + n[2] * n[2])));
    if (length < 1e-6f) return {};
    return {n[0] / length, n[1] / length, n[2] / length};
}

bool within(int side) { return side > 0 && side <= kMostSide; }

class FaceTextures {
public:
    explicit FaceTextures(const Services& s) : main_(s.main), models_(s.models), textures_(s.textures) {}

    Reply list(const Value& args) const {
        const bool detail = flag_or(args, "detail", false);
        const auto part = text_of(args, "part");
        const auto wanted = ints_of(args, "face_ids");
        const int from = std::max(0, int_or(args, "offset", 0)), most = std::max(1, int_or(args, "limit", 200));
        return main_.run([&]() -> Reply {
            const auto model = this->model();
            const auto state = model->state();
            const auto outlines = face_outlines(model->model());
            std::map<int, MappingRecord> mappings;
            for (const MappingRecord& m : mappings_of(model->model())) mappings.emplace(m.map.face_id, m);
            std::map<int, std::string> materials;
            for (const MaterialRecord& m : materials_of(model->model())) materials.emplace(m.id, m.name);
            int total = 0;
            Array rows;
            for (int face = 0; face < static_cast<int>(outlines.size()); ++face) {
                const std::vector<float>& outline = outlines[static_cast<std::size_t>(face)];
                if (outline.empty()) continue;
                const int of = state->part_of_face(face);
                const std::string name = of < 0 ? "" : state->parts[static_cast<std::size_t>(of)].name;
                if ((part && (of < 0 || name != *part)) || (wanted && !std::ranges::contains(*wanted, face))) continue;
                if (++total <= from || static_cast<int>(rows.size()) >= most) continue;

                const auto mapping = mappings.find(face);
                const co_face_mapping map = mapping == mappings.end() ? co_face_mapping{face, 0, 0, 0, 1, 1, 0, 1} : mapping->second.map;
                const auto picture = model->file().pictures.find(map.material_id);
                const bool shown = mapping != mappings.end() && picture != model->file().pictures.end();
                const int width = shown ? picture->second->image.width : 0, height = shown ? picture->second->image.height : 0;
                const auto looks = normal(outline);
                Fields row;
                row.add("faceId", face).add("materialId", map.material_id);
                if (!detail) {
                    rows.push_back(row.add("w", width).add("h", height).add("orientation", direction(looks)).unless_empty("part", name));
                    continue;
                }
                const auto material = materials.find(map.material_id);
                if (mapping == mappings.end()) row.add("materialName", "Default (no per-face mapping)");
                else if (material != materials.end()) row.add("materialName", material->second);
                const auto size = face_texture_size(outline).value_or(std::array{0, 0});
                row.add("gpuTextureId", shown ? map.material_id : 0).add("textureWidth", width).add("textureHeight", height);
                row.add("vertexCount", static_cast<int>(outline.size() / 3)).add("normal", exact(looks)).add("orientation", direction(looks));
                row.add("uvRotationDegrees", map.uv_rotation_degrees).add("uvRegion", exact(std::array{map.u0, map.v0, map.u1, map.v1})).unless_empty("partName", name);
                row.add("hasMapping", mapping != mappings.end()).add("suggestedWidth", size[0]).add("suggestedHeight", size[1]).add("autoResize", map.auto_resize != 0);
                rows.push_back(row);
            }
            return Object{{"total", total}, {"offset", from}, {"faces", std::move(rows)}};
        });
    }

    Reply region(const Value& args) const {
        const int face = need_int(args, "face_id");
        const Box b{need_int(args, "x"), need_int(args, "y"), need_int(args, "w"), need_int(args, "h")};
        return main_.run([&]() -> Reply {
            const Pixels p = shown_by(*model(), face).pixels;
            if (b.w <= 0 || b.h <= 0 || b.x < 0 || b.y < 0 || b.w > p.width() - b.x || b.h > p.height() - b.y) {
                throw Refusal(std::format("Region out of bounds: {}x{} at ({},{}) on {}x{} texture", b.w, b.h, b.x, b.y, p.width(), p.height()));
            }
            return Object{{"faceId", face}, {"x", b.x}, {"y", b.y}, {"width", b.w}, {"height", b.h}, {"rgba", rgba_list(p, b)}};
        });
    }

    Reply describe(const Value& args) const {
        const int face = need_int(args, "face_id");
        const PixelTextOptions options = PixelTextOptions::of(args);
        return main_.run([&] {
            const Pixels p = shown_by(*model(), face).pixels;
            return describe_pixels(p, pixel_rect(args, p.width(), p.height(), "texture"), options);
        });
    }

    Reply paint_grid(const Value& args) const {
        const int face = need_int(args, "face_id");
        return put(face, "Paint Grid", pixel_grid(args));
    }
    Reply set_pixels(const Value& args) const {
        const int face = need_int(args, "face_id");
        return put(face, "Set Pixels", pixel_list(args));
    }
    Reply fill(const Value& args) const {
        const auto c = need_rgba(args, "color");
        const int face = need_int(args, "face_id");
        const auto rect = ints_of(args, "rect");
        if (rect && rect->size() != 4) throw Refusal("rect must be [x,y,w,h]");
        return draw(face, rect ? "Fill Rect" : "Fill", [&](const Pixels& p, const paint::Writer& write) {
            const Box all{0, 0, p.width(), p.height()};
            return paint::draw_rectangle_on(all, write, rect ? Box{(*rect)[0], (*rect)[1], (*rect)[2], (*rect)[3]} : all, paint::pack(c[0], c[1], c[2], c[3]), true);
        });
    }

    Reply create(const Value& args) const {
        const Array* const given = args["faces"].array();
        if (!given || given->empty()) throw Refusal("'faces' must be a non-empty array of face spec objects");
        std::vector<NewFaceTexture> faces;
        for (std::size_t i = 0; i < given->size(); ++i) {
            const Value& f = (*given)[i];
            if (!f.object()) throw Refusal("faces[" + std::to_string(i) + "] must be an object");
            const int face = need_int(f, "face_id"), width = need_int(f, "width"), height = need_int(f, "height");
            const auto c = need_rgba(f, "color");
            faces.push_back({face, width, height, paint::pack(c[0], c[1], c[2], c[3])});
        }
        return main_.run([&]() -> Reply {
            const auto model = this->model_to_edit();
            const auto outlines = face_outlines(model->model());
            need_free(*model, faces, outlines);
            const auto materials = create_face_textures(*model, faces);
            Array out;
            for (std::size_t i = 0; i < faces.size(); ++i) {
                const NewFaceTexture& f = faces[i];
                const auto size = face_texture_size(outlines[static_cast<std::size_t>(f.face)]).value_or(std::array{0, 0});
                out.push_back(Object{{"faceId", f.face}, {"materialId", materials[i]}, {"gpuTextureId", materials[i]}, {"width", f.width}, {"height", f.height},
                                     {"suggestedWidth", size[0]}, {"suggestedHeight", size[1]}});
            }
            return out;
        });
    }

    Reply resize(const Value& args) const {
        const int face = need_int(args, "face_id"), width = need_int(args, "width"), height = need_int(args, "height");
        return main_.run([&]() -> Reply {
            if (!within(width) || !within(height)) throw Refusal(std::format("Dimensions must be in [1,{}]: {}x{}", kMostSide, width, height));
            const auto model = this->model_to_edit();
            if (!mapping_at(model->model(), face)) throw Refusal("Face " + std::to_string(face) + " has no texture mapping");
            const int material = shown_by(*model, face).material;
            const bool changed = resize_face_texture(*model, face, width, height);
            follow();
            return Object{{"faceId", face}, {"materialId", material}, {"gpuTextureId", material}, {"width", width}, {"height", height}, {"changed", changed}};
        });
    }

private:
    // What is painted on an open face belongs to its model first.
    void follow() const {
        if (textures_) textures_->flush();
    }
    std::shared_ptr<MeshDocument> model() const {
        if (!models_ || !models_->model()) throw Refusal("Viewport is not connected — load a model first");
        follow();
        return models_->model();
    }
    std::shared_ptr<MeshDocument> model_to_edit() const {
        if (textures_ && textures_->busy()) throw Refusal("busy: somebody is painting in the texture editor — try again when it is done");
        model();
        return need_model(models_);
    }

    struct Shown {
        int material;
        Pixels pixels;
    };
    static Shown shown_by(const MeshDocument& model, int face) {
        const auto mapping = mapping_at(model.model(), face);
        if (!mapping) throw Refusal("Face " + std::to_string(face) + " has no texture mapping — create one with model_face_create_textures");
        const int material = mapping->map.material_id;
        const auto picture = model.file().pictures.find(material);
        if (picture == model.file().pictures.end()) throw Refusal("Material " + std::to_string(material) + " has no GPU texture");
        return {material, paint::pixels_of(picture->second->image)};
    }

    // Of all of them, before anything is made.
    static void need_free(const MeshDocument& model, const std::vector<NewFaceTexture>& faces, const std::vector<std::vector<float>>& outlines) {
        std::vector<int> seen;
        for (const NewFaceTexture& f : faces) {
            if (!within(f.width) || !within(f.height)) throw Refusal(std::format("Dimensions must be in [1,{}] (face {}): {}x{}", kMostSide, f.face, f.width, f.height));
            if (f.face < 0 || f.face >= static_cast<int>(outlines.size()) || outlines[static_cast<std::size_t>(f.face)].empty()) {
                throw Refusal("Face " + std::to_string(f.face) + " does not exist");
            }
            if (std::ranges::contains(seen, f.face)) throw Refusal("Duplicate face " + std::to_string(f.face) + " in batch");
            seen.push_back(f.face);
            const auto mapping = mapping_at(model.model(), f.face);
            if (mapping && mapping->map.material_id != 0 && material_at(model.model(), mapping->map.material_id)) {
                throw Refusal(std::format("Face {} already has a non-default material ({}) — use model_face_open instead", f.face, mapping->map.material_id));
            }
        }
    }

    Reply draw(int face, const char* what, const std::function<int(const Pixels&, const paint::Writer&)>& paint) const {
        return main_.run([&]() -> Reply {
            const auto model = this->model_to_edit();
            Shown shown = shown_by(*model, face);
            bool painted = false;
            const int changed = paint(shown.pixels, [&](int x, int y, Color c) {
                if (!shown.pixels.has(x, y) || shown.pixels.at(x, y) == c) return 0;
                shown.pixels.put(x, y, c);
                painted = true;
                return 1;
            });
            if (painted) paint_material(*model, "Face " + std::to_string(face) + " " + what, shown.material, shown.pixels);
            follow();
            return Object{{"faceId", face}, {"pixelsChanged", changed}, {"hasDirty", painted}};
        });
    }
    Reply put(int face, const char* what, const std::vector<PixelWrite>& pixels) const {
        return draw(face, what, [&](const Pixels&, const paint::Writer& write) {
            int changed = 0;
            for (const PixelWrite& p : pixels) changed += write(p.x, p.y, p.color);
            return changed;
        });
    }

    MainThread& main_;
    ModelDesk* models_;
    TextureDesk* textures_;
};

}  // namespace

ToolGroup face_texture_tools(const Services& s) {
    ToolGroup g = contract_group("texture.faces");
    const FaceTextures f(s);
    const auto handle = [&](std::string_view name, Reply (FaceTextures::*what)(const Value&) const) {
        g.handle(name, [f, what](const Value& args) { return (f.*what)(args); });
    };
    handle("model_face_list_textures", &FaceTextures::list);
    handle("model_face_get_region", &FaceTextures::region);
    handle("model_face_describe", &FaceTextures::describe);
    handle("model_face_paint_grid", &FaceTextures::paint_grid);
    handle("model_face_set_pixels", &FaceTextures::set_pixels);
    handle("model_face_fill", &FaceTextures::fill);
    handle("model_face_create_textures", &FaceTextures::create);
    handle("model_face_resize_texture", &FaceTextures::resize);
    return g;
}

}  // namespace mason::editor::agent
