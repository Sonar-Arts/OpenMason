#include "agent/args.hpp"
#include "agent/json_text.hpp"  // exact
#include "agent/model_desk.hpp"
#include "agent/pixel_text.hpp"
#include "agent/services.hpp"
#include "agent/texture_desk.hpp"
#include "agent/texture_palettes.hpp"
#include "agent/texture_picture.hpp"

#include <algorithm>
#include <cctype>
#include <format>

namespace mason::editor::agent {

using paint::Box;
using paint::Color;
using paint::LayerStack;
using paint::Pixels;
using paint::Stroke;
using paint::TextureDocument;
using paint::Writer;
using Texture = TextureDesk::Texture;

namespace {

constexpr int kMostSide = 4096, kMostFaceSide = 1024;
constexpr int kFar = 1'000'000;  // a line has to end somewhere, while everybody waits for it

std::string trimmed(std::string_view s) {
    const auto from = s.find_first_not_of(" \t\r\n"), to = s.find_last_not_of(" \t\r\n");
    return from == std::string_view::npos ? std::string() : std::string(s.substr(from, to - from + 1));
}

// Left out, or a number.
std::optional<int> given_int(const Value& args, std::string_view key) { return args[key].is_null() ? std::nullopt : std::optional(need_int(args, key)); }
std::optional<bool> given_flag(const Value& args, std::string_view key) { return args[key].is_null() ? std::nullopt : std::optional(need_flag(args, key)); }

std::optional<std::string> document_of(const Value& args) {
    const auto id = text_of(args, "document");
    return id ? std::optional(trimmed(*id)) : std::nullopt;
}

Color need_color(const Value& args) {
    const auto c = need_rgba(args, "color");
    return paint::pack(c[0], c[1], c[2], c[3]);
}

Box box_of(const std::vector<int>& r) {
    if (r.size() != 4) throw Refusal("rect must be [x,y,w,h]");
    return {r[0], r[1], r[2], r[3]};
}

void need_near(std::initializer_list<int> coordinates) {
    for (const int c : coordinates) {
        if (c < -kFar || c > kFar) throw Refusal(std::format("Coordinate {} is too far from the canvas (at most {})", c, kFar));
    }
}

Box whole(const Pixels& p) { return {0, 0, p.width(), p.height()}; }

void need_layer(const LayerStack& layers, int index) {
    if (index < 0 || index >= layers.size()) throw Refusal(std::format("Layer index {} out of range [0, {}]", index, layers.size() - 1));
}

Object canvas_info(const TextureDocument& t) {
    const LayerStack& l = t.layers();
    return {{"width", t.width()}, {"height", t.height()}, {"layerCount", l.size()}, {"activeLayerIndex", l.active_index()}, {"activeLayerName", l.active().name},
            {"canUndo", t.history().can_undo()}, {"canRedo", t.history().can_redo()}};
}

Array layer_list(const LayerStack& layers) {
    Array out;
    for (int i = 0; i < layers.size(); ++i) {
        const paint::Layer& l = layers.at(i);
        out.push_back(Object{{"index", i}, {"name", l.name}, {"visible", l.visible}, {"opacity", exact(l.opacity)}, {"active", i == layers.active_index()}});
    }
    return out;
}

constexpr std::array<const char*, 4> kMirrors{"none", "horizontal", "vertical", "quadrant"};  // as paint::Mirror

Value status(TextureDesk& desk) {
    Array open;
    const Texture front = desk.front();
    for (const auto& d : desk.documents().all()) {
        const auto t = std::static_pointer_cast<TextureDocument>(d);
        Fields row;
        row.add("id", desk.id_of(t)).add("title", t->title()).add("kind", t->face() ? "face" : "texture");
        if (!t->face()) row.unless_empty("path", to_utf8(t->path()));
        row.add("dirty", t->unsaved()).add("width", t->width()).add("height", t->height());
        if (t->face()) row.add("faceId", t->face()->face);
        open.push_back(row.add("active", t == front));
    }
    const auto& face = front ? front->face() : std::nullopt;
    Fields out;
    out.add("windowVisible", desk.shown()).add("documents", std::move(open));
    if (front) out.add("activeDocument", desk.id_of(front));
    out.add("faceRegionActive", face.has_value()).add("faceMaterialId", face ? face->material : -1);
    if (face) {
        const auto at = [&](std::size_t i) { return paint::java_round(face->uv[i] * static_cast<float>(i % 2 ? front->height() : front->width())); };
        out.add("faceRegionPx", Array{at(0), at(1), at(2), at(3)});
    }
    if (front) out.add("canvas", canvas_info(*front));
    out.add("currentTool", desk.painter().tool().name()).add("symmetry", kMirrors[static_cast<std::size_t>(desk.painter().symmetry.mode)]);
    if (front && front->has_selection()) {
        const Box& b = front->selection()->bounds();
        out.add("selection", Array{b.x, b.y, b.w, b.h});
    }
    return out;
}

Value tool_status(const paint::Painter& p) {
    Array names;
    for (const auto& t : p.tools()) names.push_back(t->name());
    return Object{{"currentTool", p.tool().name()}, {"availableTools", std::move(names)},
                  {"currentColor", Array{paint::red(p.color), paint::green(p.color), paint::blue(p.color), paint::alpha(p.color)}}};
}

class Textures {
public:
    explicit Textures(const Services& s) : main_(s.main), files_(s.files), desk_(s.textures), models_(s.models) {}

    // ---- To read
    Reply canvas(const Value& args) const {
        return read(args, [](const Texture& t) { return Value(canvas_info(*t)); });
    }
    Reply layers(const Value& args) const {
        return read(args, [](const Texture& t) { return Value(layer_list(t->layers())); });
    }
    Reply region(const Value& args) const {
        const Box b{need_int(args, "x"), need_int(args, "y"), need_int(args, "w"), need_int(args, "h")};
        return read(args, [&](const Texture& t) -> Value {
            if (b.w <= 0 || b.h <= 0 || b.x < 0 || b.y < 0 || b.w > t->width() - b.x || b.h > t->height() - b.y) {
                throw Refusal(std::format("Region out of bounds: {}x{} at ({},{}) on {}x{} canvas", b.w, b.h, b.x, b.y, t->width(), t->height()));
            }
            return Object{{"x", b.x}, {"y", b.y}, {"width", b.w}, {"height", b.h}, {"rgba", rgba_list(t->canvas(), b)}};
        });
    }
    Reply describe(const Value& args) const {
        const auto layer = given_int(args, "layer");
        const PixelTextOptions options = PixelTextOptions::of(args);
        return read(args, [&](const Texture& t) {
            const LayerStack& l = t->layers();
            if (layer && *layer >= 0) need_layer(l, *layer);
            const std::shared_ptr<const Pixels> pixels = !layer ? l.active().pixels : *layer < 0 ? l.composite() : l.at(*layer).pixels;
            return describe_pixels(*pixels, pixel_rect(args, t->width(), t->height(), "canvas"), options);
        });
    }
    Reply capture(const Value& args) const {
        const CanvasPicture picture = CanvasPicture::of(args);
        const auto layer = given_int(args, "layer");
        const auto id = text_of(args, "document");
        const Pixels pixels = main_.run([&] {
            const Texture t = id ? desk().find(*id) : desk().front();
            if (!t) {
                throw Refusal(id ? "No open texture document '" + *id + "' — see tex_editor_status"
                                 : "No texture is open in the texture editor — tex_open_editor or tex_load_project first");
            }
            const LayerStack& l = t->layers();
            if (layer && (*layer < 0 || *layer >= l.size())) throw Refusal(std::format("Layer index {} out of range 0-{}", *layer, l.size() - 1));
            return layer ? *l.at(*layer).pixels : *l.composite();
        });
        return Picture{picture.png(pixels)};
    }

    // ---- To paint: a step each
    Reply set_pixels(const Value& args) const {
        const std::vector<PixelWrite> pixels = pixel_list(args);
        return put(args, "Set Pixels", pixels);
    }
    Reply paint_grid(const Value& args) const {
        const std::vector<PixelWrite> pixels = pixel_grid(args);
        return put(args, "Paint Grid", pixels);
    }
    Reply fill(const Value& args) const {
        const Color c = need_color(args);
        const auto rect = ints_of(args, "rect");
        const std::optional<Box> at = rect ? std::optional(box_of(*rect)) : std::nullopt;
        return draw(args, at ? "Fill Rect" : "Fill Canvas", [&](const Pixels& p, const Writer& write) {
            return paint::draw_rectangle_on(whole(p), write, at.value_or(whole(p)), c, true);
        });
    }
    Reply rectangle(const Value& args) const {
        const Color c = need_color(args);
        const Box at = box_of(need_ints(args, "rect"));
        const bool filled = flag_or(args, "filled", true);
        return draw(args, filled ? "Fill Rect" : "Rect", [&](const Pixels& p, const Writer& write) {
            return at.w <= 0 || at.h <= 0 ? 0 : paint::draw_rectangle_on(whole(p), write, at, c, filled);
        });
    }
    Reply ellipse(const Value& args) const {
        const Color c = need_color(args);
        const Box in = box_of(need_ints(args, "rect"));
        const bool filled = flag_or(args, "filled", true);
        if (in.w <= 0 || in.h <= 0) throw Refusal("w and h must be positive");
        return draw(args, "Ellipse", [&](const Pixels& p, const Writer& write) { return paint::draw_ellipse_on(whole(p), write, in, c, filled); });
    }
    Reply line(const Value& args) const {
        const Color c = need_color(args);
        const paint::Point from{need_int(args, "x0"), need_int(args, "y0")}, to{need_int(args, "x1"), need_int(args, "y1")};
        need_near({from.x, from.y, to.x, to.y});
        return draw(args, "Line", [&](const Pixels&, const Writer& write) { return paint::draw_line(write, from, to, c); });
    }
    Reply flood(const Value& args) const {
        const Color c = need_color(args);
        const paint::Point from{need_int(args, "x"), need_int(args, "y")};
        return edit(args, "Flood Fill", [&](const Texture& t, Stroke& stroke, const Writer& write) {
            const Pixels& p = *stroke.pixels();
            if (!p.has(from.x, from.y)) throw Refusal(std::format("Flood origin out of bounds: ({},{})", from.x, from.y));
            return paint::draw_flood(p, write, [on = t->surface()](int x, int y) { return on.allows(x, y); }, from, c);
        });
    }
    Reply outline(const Value& args) const {
        const bool inside = flag_or(args, "inside", false);
        const std::optional<Color> c = args["color"].is_null() ? std::nullopt : std::optional(need_color(args));
        return draw(args, inside ? "Inner Outline" : "Outline", [&](const Pixels& p, const Writer& write) { return paint::draw_outline(p, write, inside, c); });
    }
    Reply noise(const Value& args) const {
        paint::NoiseSettings n;
        const std::string kind = lower(trimmed(text_of(args, "generator").value_or("simplex")));
        const auto it = std::ranges::find(paint::NoiseSettings::kNames, kind, [](const char* name) { return lower(name); });
        if (it == paint::NoiseSettings::kNames.end()) throw Refusal("Unknown noise generator '" + *text_of(args, "generator") + "' (valid: simplex, value, white)");
        const auto part = [&](std::string_view key, double usual) { return static_cast<float>(number_of(args, key).value_or(usual)); };
        n.kind = static_cast<paint::NoiseSettings::Kind>(it - paint::NoiseSettings::kNames.begin());
        n.seed = int_or(args, "seed", 0);
        n.strength = part("strength", 0.3), n.scale = part("scale", 4), n.gradient = flag_or(args, "gradient", false);
        n.blur = part("blur", 0), n.octaves = int_or(args, "octaves", 1), n.spread = part("spread", 0.5), n.softness = part("edge_softness", 0);
        return edit(args, "Noise", [&](const Texture& t, Stroke& stroke, const Writer&) {
            Pixels& p = *stroke.pixels();
            const std::vector<Color> before = p.all();
            paint::apply_noise(t->surface(), n);
            for (int y = 0; y < p.height(); ++y) {
                for (int x = 0; x < p.width(); ++x) {
                    if (const Color was = before[p.index(x, y)]; was != p.at(x, y)) stroke.record(x, y, was, p.at(x, y));
                }
            }
            return static_cast<int>(stroke.size());
        });
    }

    // ---- Layers: a step each
    Reply add_layer(const Value& args) const {
        const auto name = text_of(args, "name");
        return change_layers(args, "Add Layer", [&](LayerStack& l) {
            l.insert(l.size(), {name ? *name : "Layer " + std::to_string(l.size() + 1), std::make_shared<Pixels>(l.width(), l.height())});
        });
    }
    Reply remove_layer(const Value& args) const {
        const int i = need_int(args, "index");
        return change_layers(args, "Remove Layer", [&](LayerStack& l) {
            need_layer(l, i);
            if (l.size() <= 1) throw Refusal("Cannot remove the last layer");
            l.remove(i);
        });
    }
    Reply duplicate_layer(const Value& args) const {
        const int i = need_int(args, "index");
        return change_layers(args, "Duplicate Layer", [&](LayerStack& l) {
            need_layer(l, i);
            l.insert(i + 1, l.at(i).copy());
        });
    }
    Reply move_layer(const Value& args) const {
        const int from = need_int(args, "from"), to = need_int(args, "to");
        return change_layers(args, "Move Layer", [&](LayerStack& l) {
            need_layer(l, from), need_layer(l, to);
            l.move(from, to);
        });
    }
    Reply set_layer(const Value& args) const {
        const int i = need_int(args, "index");
        const auto active = given_flag(args, "active"), visible = given_flag(args, "visible");
        const auto name = text_of(args, "name");
        const auto opacity = number_of(args, "opacity");
        return change_layers(args, "Set Layer", [&](LayerStack& l) {
            need_layer(l, i);
            if (opacity && !(*opacity >= 0 && *opacity <= 1)) throw Refusal("opacity must be in [0, 1]");
            if (name) l.rename(i, *name);
            if (visible) l.show(i, *visible);
            if (opacity) l.set_opacity(i, static_cast<float>(*opacity));
            if (active.value_or(false)) l.activate(i);
        });
    }
    Reply merge_layer(const Value& args) const {
        const int i = need_int(args, "index");
        return change_layers(args, "Merge Layer Down", [&](LayerStack& l) {
            need_layer(l, i);
            if (i == 0) throw Refusal("Layer 0 has nothing below it");
            l.merge_down(i);
        });
    }

    // ---- What is open
    Reply now() const {
        return main_.run([&] { return status(desk()); });
    }
    Reply open(const Value& args) const {
        const auto face = given_int(args, "face_id"), width = given_int(args, "width"), height = given_int(args, "height");
        return main_.run([&] {
            if (face) {
                open_face(*face);
            } else if (width || height) {
                if (!width || !height) throw Refusal("width and height must be given together");
                if (*width < 1 || *height < 1 || *width > kMostSide || *height > kMostSide) {
                    throw Refusal(std::format("Canvas size must be within [1, {}]: {}x{}", kMostSide, *width, *height));
                }
                desk().create(*width, *height);
            } else if (desk().front()) {
                desk().show();
            } else {
                desk().create(16, 16);
            }
            return status(desk());
        });
    }
    Reply load(const Value& args) const {
        const std::string file = need_text(args, "file_path");
        return main_.run([&] {
            if (!desk().open(from_utf8(file), nullptr)) throw Refusal("Failed to load texture project: " + file);
            return status(desk());
        });
    }
    Reply save(const Value& args) const {
        const auto [texture, file] = main_.run([&] {
            const Texture t = need_texture_to_edit(desk_, document_of(args));
            return std::pair(t, t->path());
        });
        return write(args, texture, file).value();
    }
    Reply close(const Value& args) const {
        const bool saves = flag_or(args, "save", false), discard = flag_or(args, "discard", false);
        if (saves && discard) throw Refusal("save and discard are mutually exclusive");
        const auto [texture, file, unsaved] = main_.run([&] {
            const Texture t = need_texture_to_edit(desk_, document_of(args));
            return std::tuple(t, t->path(), t->unsaved());
        });
        std::optional<WriteOutcome> saved;
        if (saves && unsaved) {
            saved = write(args, texture, file);
            if (!saved->ok) return Object{{"closed", false}, {"save", saved->value()}};  // it stays open, with what was painted
        }
        return main_.run([&]() -> Reply {
            if (texture->unsaved() && !discard) {
                throw Refusal("Texture '" + texture->title() + "' (" + desk().id_of(texture) + ") has unsaved changes — pass save:true to save it and close, or discard:true "
                              "to drop them");
            }
            desk().close(texture);
            if (!saves) return status(desk());
            Fields out;
            out.add("closed", true);
            if (saved) out.add("save", saved->value());
            return out.add("editor", status(desk()));
        });
    }
    Reply export_png(const Value& args) const {
        const Texture texture = main_.run([&] { return need_texture_to_edit(desk_, document_of(args)); });
        return files_
            .save({.kind = core_write_kind("png"), .path = text_of(args, "file_path"), .prompt = flag_or(args, "prompt", false), .overwrite = flag_or(args, "overwrite", false),
                   .name = "texture"},
                  [&](const fs::path& p) {
                      std::string error;
                      if (!write_file(p, paint::write_png(*texture->layers().composite()), &error)) throw std::runtime_error(error);
                      return true;
                  })
            .value();
    }
    Reply flush() const {
        return main_.run([&] {
            desk().flush();
            return status(desk());
        });
    }
    Reply resize_face(const Value& args) const {
        const int width = need_int(args, "width"), height = need_int(args, "height");
        return main_.run([&]() -> Reply {
            const Texture t = need_texture_to_edit(desk_, std::nullopt);
            if (!t->face()) throw Refusal("Texture '" + t->title() + "' is not a model face — tex_open_editor {face_id} first");
            if (width <= 0 || height <= 0) throw Refusal(std::format("Dimensions must be positive: {}x{}", width, height));
            desk().resize_face(t, std::min(width, kMostFaceSide), std::min(height, kMostFaceSide));
            return canvas_info(*t);
        });
    }

    // ---- What is painted with
    Reply select(const Value& args) const {
        const auto rect = ints_of(args, "rect");
        return main_.run([&] {
            const Texture t = need_texture_to_edit(desk_, document_of(args));
            if (!rect) {
                t->select(nullptr);
                return status(desk());
            }
            if (rect->size() != 4 || (*rect)[2] <= 0 || (*rect)[3] <= 0) throw Refusal("rect must be [x,y,w,h] with positive w,h");
            const Box b = box_of(*rect);
            need_near({b.x, b.y, b.w, b.h});
            t->select(paint::Selection::rectangle(b.x, b.y, b.x + b.w - 1, b.y + b.h - 1));
            return status(desk());
        });
    }
    Reply mirror(const Value& args) const {
        const auto mode = text_of(args, "mode");
        const auto x = given_int(args, "offset_x"), y = given_int(args, "offset_y");
        const auto axes = given_flag(args, "show_axes");
        return main_.run([&] {
            paint::Symmetry& s = desk().painter().symmetry;
            if (mode) {
                const auto it = std::ranges::find(kMirrors, lower(trimmed(*mode)), [](const char* m) { return std::string(m); });
                if (it == kMirrors.end()) throw Refusal("Unknown symmetry mode '" + *mode + "' (valid: none, horizontal, vertical, quadrant)");
                s.mode = static_cast<paint::Mirror>(it - kMirrors.begin());
            }
            if (x) s.offset_x = *x;
            if (y) s.offset_y = *y;
            if (axes) s.show_axes = *axes;
            return status(desk());
        });
    }
    Reply take_tool(const Value& args) const {
        const auto name = text_of(args, "tool");
        const std::optional<Color> color = args["color"].is_null() ? std::nullopt : std::optional(need_color(args));
        return main_.run([&] {
            paint::Painter& p = desk().painter();
            if (name) {
                const auto it = std::ranges::find(p.tools(), lower(trimmed(*name)), [](const auto& t) { return lower(t->name()); });
                if (it == p.tools().end()) {
                    std::string all;
                    for (const auto& t : p.tools()) all += (all.empty() ? "" : ", ") + std::string(t->name());
                    throw Refusal("Unknown tool '" + *name + "' (valid: " + all + ")");
                }
                if (desk().busy()) throw Refusal("busy: somebody is painting in the texture editor — try again when it is done");
                desk().settle();
                p.take((*it)->id());
            }
            if (color) desk().take_color(*color);
            return tool_status(p);
        });
    }

private:
    TextureDesk& desk() const {
        if (!desk_) throw Refusal("Texture editor not initialized");
        return *desk_;
    }

    template <typename F>
    Reply read(const Value& args, F what) const {
        return main_.run([&] { return what(need_texture(desk_, document_of(args))); });
    }

    // One step on the active layer, within its face and what is selected; none when nothing is another colour then.
    using Edit = std::function<int(const Texture& t, Stroke& stroke, const Writer& write)>;
    Reply edit(const Value& args, const char* label, const Edit& what) const {
        return main_.run([&]() -> Reply {
            const Texture t = need_texture_to_edit(desk_, document_of(args));
            const auto stroke = std::make_shared<Stroke>(t->layers().active().pixels);
            const paint::Surface on = t->surface();
            const int changed = what(t, *stroke, [&](int x, int y, Color c) {
                const Color before = on.pixels.at(x, y);
                if (before == c || !on.allows(x, y)) return 0;
                stroke->record(x, y, before, c);
                on.pixels.put(x, y, c);
                return 1;
            });
            return Object{{"pixelsChanged", changed}, {"recorded", t->commit(label, stroke)}};
        });
    }
    Reply draw(const Value& args, const char* label, const std::function<int(const Pixels&, const Writer&)>& what) const {
        return edit(args, label, [&](const Texture&, Stroke& stroke, const Writer& write) { return what(*stroke.pixels(), write); });
    }
    Reply put(const Value& args, const char* label, const std::vector<PixelWrite>& pixels) const {
        return draw(args, label, [&](const Pixels&, const Writer& write) {
            int changed = 0;
            for (const PixelWrite& p : pixels) changed += write(p.x, p.y, p.color);
            return changed;
        });
    }

    Reply change_layers(const Value& args, const char* label, const std::function<void(LayerStack&)>& what) const {
        return main_.run([&]() -> Reply {
            const Texture t = need_texture_to_edit(desk_, document_of(args));
            t->change_layers(label, what);
            return layer_list(t->layers());
        });
    }

    void open_face(int face) const {
        if (!models_ || !models_->model()) throw Refusal("Viewport is not connected — load a model first");
        const auto model = need_model(models_);
        const int faces = med_face_outlines(model->model());
        if (face < 0 || face >= faces) throw Refusal(std::format("Face {} out of range [0, {}] — see model_face_list_textures", face, faces - 1));
        try {
            desk().open_face(model, face);
        } catch (const std::exception&) {
            throw Refusal(std::format("Face {} could not be opened for editing (unknown face, or no model loaded)", face));
        }
    }

    // To its own file unless another is given, or somebody is to be asked.
    WriteOutcome write(const Value& args, const Texture& texture, const fs::path& own) const {
        const auto path = text_of(args, "file_path");
        const bool prompt = flag_or(args, "prompt", false);
        const bool in_place = !path && !prompt && !own.empty();
        const auto put = [&](const fs::path& p) {
            std::string error;
            const SaveResult r = in_place ? texture->save(false, &error) : texture->save_as(p, &error);
            if (r == SaveResult::changed) throw std::runtime_error("the file was changed by another program since it was opened — pass file_path and overwrite:true to replace it");
            if (r != SaveResult::saved) throw std::runtime_error(error);
            desk().saved(texture);
            return true;
        };
        if (in_place) return files_.save_in_place(own, put);
        return files_.save({.kind = core_write_kind("omt"), .path = path, .prompt = prompt, .overwrite = flag_or(args, "overwrite", false), .name = "texture"}, put);
    }

    MainThread& main_;
    FileWriter& files_;
    TextureDesk* desk_;
    ModelDesk* models_;
};

}  // namespace

ToolGroup texture_tools(const Services& s) {
    ToolGroup g = contract_group("texture.editor");
    const Textures t(s);
    const auto handle = [&](std::string_view name, Reply (Textures::*what)(const Value&) const) {
        g.handle(name, [t, what](const Value& args) { return (t.*what)(args); });
    };
    handle("tex_get_canvas_info", &Textures::canvas);
    handle("tex_get_region", &Textures::region);
    handle("tex_list_layers", &Textures::layers);
    handle("canvas_capture", &Textures::capture);
    handle("tex_describe", &Textures::describe);
    handle("tex_set_pixels", &Textures::set_pixels);
    handle("tex_fill", &Textures::fill);
    handle("tex_line", &Textures::line);
    handle("tex_rect", &Textures::rectangle);
    handle("tex_ellipse", &Textures::ellipse);
    handle("tex_flood", &Textures::flood);
    handle("tex_noise", &Textures::noise);
    handle("tex_outline", &Textures::outline);
    handle("tex_paint_grid", &Textures::paint_grid);
    handle("tex_layer_add", &Textures::add_layer);
    handle("tex_layer_remove", &Textures::remove_layer);
    handle("tex_layer_duplicate", &Textures::duplicate_layer);
    handle("tex_layer_move", &Textures::move_layer);
    handle("tex_layer_set", &Textures::set_layer);
    handle("tex_layer_merge_down", &Textures::merge_layer);
    handle("tex_open_editor", &Textures::open);
    handle("tex_load_project", &Textures::load);
    handle("tex_save_project", &Textures::save);
    handle("tex_close_document", &Textures::close);
    handle("tex_export_png", &Textures::export_png);
    handle("tex_resize_face_texture", &Textures::resize_face);
    handle("tex_set_selection", &Textures::select);
    handle("tex_set_symmetry", &Textures::mirror);
    handle("tex_set_tool", &Textures::take_tool);
    g.handle("tex_editor_status", [t](const Value&) { return t.now(); });
    g.handle("tex_flush", [t](const Value&) { return t.flush(); });
    handle_palettes(g, s);
    return g;
}

}  // namespace mason::editor::agent
