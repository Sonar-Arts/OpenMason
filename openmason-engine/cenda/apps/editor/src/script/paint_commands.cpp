#include "script/paint_commands.hpp"

#include "agent/pixel_text.hpp"
#include "model/face_texture.hpp"

namespace mason::editor::script {

using paint::Box;
using paint::Color;
using paint::Pixels;
using paint::Point;
using paint::Writer;

namespace {

constexpr int kMostPixels = 1024;  // a side
constexpr std::string_view kNoises[] = {"SIMPLEX", "VALUE", "WHITE"};  // NoiseSettings::Kind

int channel(int c) {
    if (c < 0 || c > 255) throw CommandError("color components must be 0..255, got " + std::to_string(c));
    return c;
}

Color color_of(const Ints& c) {
    if (c.size() != 4) throw CommandError("color must be [r,g,b,a] with values 0..255");
    return paint::pack(channel(c[0]), channel(c[1]), channel(c[2]), channel(c[3]));
}

std::optional<Box> box_of(const std::optional<Ints>& r) {
    if (!r) return std::nullopt;
    if (r->size() != 4 || (*r)[2] <= 0 || (*r)[3] <= 0) throw CommandError("rect must be [x,y,w,h] with positive w and h");
    return Box{(*r)[0], (*r)[1], (*r)[2], (*r)[3]};
}
Box need_box(const std::optional<Ints>& r) {
    if (!r) throw CommandError("rect is required: [x,y,w,h]");
    return *box_of(r);
}

void check_flat(const Ints& flat) {
    if (flat.empty() || flat.size() % 6 != 0) throw CommandError("pixels must be a flat [x,y,r,g,b,a, ...] array, 6 ints per pixel");
}
void write_flat(const Ints& flat, const Writer& write) {
    for (std::size_t i = 0; i < flat.size(); i += 6) {
        write(flat[i], flat[i + 1], paint::pack(channel(flat[i + 2]), channel(flat[i + 3]), channel(flat[i + 4]), channel(flat[i + 5])));
    }
}

Value region_of(const Pixels& p, const Box& at, const char* what) {
    const auto last = [](int from, int size) { return static_cast<std::int64_t>(from) + size - 1; };
    if (at.w <= 0 || at.h <= 0 || !p.has(at.x, at.y) || last(at.x, at.w) >= p.width() || last(at.y, at.h) >= p.height()) {
        throw CommandError("region out of bounds: " + std::to_string(at.w) + "x" + std::to_string(at.h) + " at (" + std::to_string(at.x) + "," + std::to_string(at.y) + ") on a " +
                           std::to_string(p.width()) + "x" + std::to_string(p.height()) + " " + what);
    }
    Array rgba;
    for (int y = at.y; y < at.y + at.h; ++y) {
        for (int x = at.x; x < at.x + at.w; ++x) {
            const Color c = p.at(x, y);
            for (const int v : {paint::red(c), paint::green(c), paint::blue(c), paint::alpha(c)}) rgba.emplace_back(v);
        }
    }
    return Object{{"x", at.x}, {"y", at.y}, {"width", at.w}, {"height", at.h}, {"rgba", std::move(rgba)}};
}

Value pair(int a, int b) { return Array{a, b}; }

}  // namespace

paint::NoiseSettings NoiseWish::settings() const {
    constexpr const char* valid = "valid: simplex, value, white";
    if (!generator || blank(*generator)) throw CommandError("generator is required", valid);
    const auto at = std::ranges::find(kNoises, upper(trimmed(*generator)));
    if (at == std::end(kNoises)) throw CommandError("Unknown noise generator '" + *generator + "'", valid);
    paint::NoiseSettings s;
    s.kind = static_cast<paint::NoiseSettings::Kind>(at - std::begin(kNoises));
    s.seed = seed, s.strength = strength, s.scale = scale, s.gradient = gradient, s.blur = blur, s.octaves = octaves, s.spread = spread, s.softness = softness;
    return s;
}

void NoiseWish::note(Object& op) const {
    op.emplace_back("generator", upper(trimmed(*generator)));
    if (seed != 0) op.emplace_back("seed", seed);
    op.emplace_back("strength", number(strength));
    op.emplace_back("scale", number(scale));
    if (gradient) op.emplace_back("gradient", true);
    if (blur != 0) op.emplace_back("blur", number(blur));
    if (octaves != 1) op.emplace_back("octaves", octaves);
    op.emplace_back("spread", number(spread));
    if (softness != 0) op.emplace_back("edge_softness", number(softness));
}

// ---- Textures of faces ---------------------------------------------------------------------------------------------------------

void TextureCommands::need_live() const {
    if (!live_) {
        throw CommandError("face-texture pixels need the live editor",
                           "headless runs author data-level materials/UVs only (define_material / set_face_material / set_face_uv)");
    }
}

std::optional<std::int32_t> TextureCommands::material_of(std::int32_t face) const {
    const auto mapping = mapping_at(models_.model(), face);
    if (!mapping || mapping->map.material_id == 0) return std::nullopt;
    const std::int32_t id = mapping->map.material_id;
    return open_.contains(id) || edit_.file().pictures.contains(id) ? std::optional(id) : std::nullopt;
}

Pixels& TextureCommands::pixels(std::int32_t material) {
    if (const auto at = open_.find(material); at != open_.end()) return at->second;
    return open_.emplace(material, paint::pixels_of(edit_.file().pictures.at(material)->image)).first->second;
}

TextureCommands::Target TextureCommands::target(const Text& given, int face) {
    need_live();
    PartRow p = models_.part(given);
    models_.check_faces(p, {face});
    const std::int32_t in_model = p.face_start + face;
    const auto material = material_of(in_model);
    if (!material) {
        throw CommandError("face " + std::to_string(face) + " of '" + p.name + "' has no texture yet",
                           "create one first: texture_create / om.tex.create(part:faces(...), {size={w,h}})");
    }
    return {std::move(p), in_model, *material, pixels(*material)};
}

void TextureCommands::keep_size(std::int32_t face) {
    auto now = mapping_at(models_.model(), face);
    if (!now || !now->map.auto_resize) return;
    now->map.auto_resize = 0;
    edit_.check(med_map_faces(models_.model(), &now->map, &now->flags, 1));
}

void TextureCommands::create(const Text& given, const Ints& faces, int width, int height, const std::optional<Ints>& color, const Text& name) {
    need_live();
    const PartRow p = models_.part(given);
    models_.check_faces(p, faces);
    const auto fits = [](int side) { return side > 0 && side <= kMostPixels; };
    if (!fits(width) || !fits(height)) {
        throw CommandError("texture size must be in [1," + std::to_string(kMostPixels) + "], got " + std::to_string(width) + "x" + std::to_string(height));
    }
    const Color fill = color ? color_of(*color) : paint::pack(255, 255, 255, 255);
    std::vector<std::int32_t> in_model;
    for (const int f : faces) {
        in_model.push_back(p.face_start + f);
        if (const auto now = mapping_at(models_.model(), in_model.back()); now && now->map.material_id != 0) {
            throw CommandError("face " + std::to_string(f) + " of '" + p.name + "' already has a texture (material " + std::to_string(now->map.material_id) + ")",
                               "paint it via om.tex.of / texture_fill, or pick unmapped faces");
        }
    }
    if (name && models_.material_named(*name)) {
        throw CommandError("A material named '" + *name + "' already exists", "material names are unique; assign it with set_face_material instead");
    }
    MaterialRecord made;
    made.id = next_material_id(models_.model(), 100);  // as every texture an agent makes
    made.name = name.value_or("Face " + std::to_string(in_model.front()));
    if (blank(made.name)) throw std::invalid_argument("name must not be null or blank");
    set_material(edit_, made);
    show_material(edit_, in_model, made.id);
    for (const std::int32_t f : in_model) keep_size(f);
    open_.insert_or_assign(made.id, Pixels(width, height, fill));
    painted_[made.id] = true;

    Object op{{"part", p.name}, {"faces", numbers(faces)}, {"size", pair(width, height)}};
    if (color) op.emplace_back("color", numbers(*color));
    if (name) op.emplace_back("name", *name);
    trace_.note("texture_create", std::move(op));
}

void TextureCommands::paint(const Text& given, int face, const char* op, Object about, const What& what) {
    const Target t = target(given, face);
    const std::uint64_t before = t.pixels.revision();
    what(t.pixels, [&](int x, int y, Color c) {
        if (!t.pixels.has(x, y) || t.pixels.at(x, y) == c) return 0;
        t.pixels.put(x, y, c);
        return 1;
    });
    if (t.pixels.revision() != before) painted_[t.material] = true;
    about.insert(about.begin(), {{"part", t.part.name}, {"face", face}});
    trace_.note(op, std::move(about));
}

void TextureCommands::set_pixels(const Text& part, int face, const Ints& flat) {
    check_flat(flat);
    paint(part, face, "texture_set_pixels", {{"pixels", numbers(flat)}}, [&](Pixels&, const Writer& write) { write_flat(flat, write); });
}

void TextureCommands::fill(const Text& part, int face, const std::optional<Ints>& rect, const Ints& color) {
    const Color c = color_of(color);
    const auto at = box_of(rect);
    Object op{{"color", numbers(color)}};
    if (rect) op.emplace_back("rect", numbers(*rect));
    paint(part, face, "texture_fill", std::move(op), [&](Pixels& p, const Writer& write) { draw_rectangle(write, at.value_or(Box{0, 0, p.width(), p.height()}), c, true); });
}

void TextureCommands::rect(const Text& part, int face, const std::optional<Ints>& rect, const Ints& color, bool filled) {
    const Color c = color_of(color);
    const Box at = need_box(rect);
    Object op{{"rect", numbers(*rect)}, {"color", numbers(color)}};
    if (filled) op.emplace_back("filled", true);
    paint(part, face, "texture_rect", std::move(op), [&](Pixels&, const Writer& write) { draw_rectangle(write, at, c, filled); });
}

void TextureCommands::line(const Text& part, int face, Point from, Point to, const Ints& color) {
    const Color c = color_of(color);
    paint(part, face, "texture_line", {{"from", pair(from.x, from.y)}, {"to", pair(to.x, to.y)}, {"color", numbers(color)}},
          [&](Pixels&, const Writer& write) { draw_line(write, from, to, c); });
}

void TextureCommands::flood(const Text& part, int face, Point at, const Ints& color) {
    const Color c = color_of(color);
    paint(part, face, "texture_flood", {{"at", pair(at.x, at.y)}, {"color", numbers(color)}},
          [&](Pixels& p, const Writer& write) { draw_flood(p, write, [&](int x, int y) { return p.has(x, y); }, at, c); });
}

void TextureCommands::noise(const Text& part, int face, const NoiseWish& wish) {
    const paint::NoiseSettings s = wish.settings();
    Object op;
    wish.note(op);
    paint(part, face, "texture_noise", std::move(op), [&](Pixels& p, const Writer&) { apply_noise({p}, s); });
}

void TextureCommands::resize(const Text& part, int face, int width, int height) {
    need_live();
    const auto fits = [](int side) { return side > 0 && side <= kMostPixels; };
    if (!fits(width) || !fits(height)) {
        throw CommandError("texture size must be in [1," + std::to_string(kMostPixels) + "], got " + std::to_string(width) + "x" + std::to_string(height));
    }
    const Target t = target(part, face);
    if (t.pixels.width() != width || t.pixels.height() != height) {
        t.pixels = t.pixels.resized(width, height);
        painted_[t.material] = true;
        std::vector<co_face_mapping> all(static_cast<std::size_t>(std::max(0, med_mappings(models_.model(), nullptr, nullptr, 0))));
        med_mappings(models_.model(), all.data(), nullptr, static_cast<std::int32_t>(all.size()));
        std::vector<std::int32_t> faces;
        for (const co_face_mapping& m : all) {
            if (m.material_id == t.material) faces.push_back(m.face_id);
        }
        show_material(edit_, faces, t.material);
    }
    keep_size(t.face);
    trace_.note("texture_resize", {{"part", t.part.name}, {"face", face}, {"size", pair(width, height)}});
}

Value TextureCommands::info(const Text& given, int face) {
    const PartRow p = models_.part(given);
    models_.check_faces(p, {face});
    const auto material = material_of(p.face_start + face);
    Object out{{"part", p.name}, {"face", face}, {"mapped", material.has_value()}, {"material", material.value_or(0)}};
    out.emplace_back("materialName", material ? Value(material_at(models_.model(), *material)->name) : Value());
    out.emplace_back("width", material ? pixels(*material).width() : 0);
    out.emplace_back("height", material ? pixels(*material).height() : 0);
    return out;
}

Value TextureCommands::region(const Text& part, int face, const Box& at) { return region_of(target(part, face).pixels, at, "texture"); }

void TextureCommands::finish() {
    for (const auto& [material, painted] : painted_) {
        if (painted && material_at(models_.model(), material)) edit_.file().pictures[material] = picture_of(open_.at(material));
    }
    painted_.clear();
}

// ---- The open texture ----------------------------------------------------------------------------------------------------------

paint::TextureDocument& CanvasCommands::need() {
    if (!texture_) {
        throw CommandError("canvas ops need a texture open in the texture editor",
                           "open one first (tex_open_editor / tex_load_project) — canvas scripting is live-only and targets the texture that is active when the run starts");
    }
    return *texture_;
}

CanvasCommands::Kept CanvasCommands::keep(const paint::TextureDocument& t) {
    Kept out{t.layers().all(), {}, t.layers().active_index()};
    for (const paint::Layer& l : out.layers) out.colors.push_back(l.pixels->all());
    return out;
}

// The same pixels as before, with their colours: earlier steps of the history paint on them.
void CanvasCommands::put_back(paint::TextureDocument& t, const Kept& k) {
    for (std::size_t i = 0; i < k.layers.size(); ++i) {
        if (k.layers[i].pixels->all() != k.colors[i]) k.layers[i].pixels->replace(k.colors[i]);
    }
    t.layers_for_scripts() = paint::LayerStack(t.width(), t.height(), k.layers, k.active);
}

paint::LayerStack& CanvasCommands::change() {
    if (!before_) before_ = keep(need());
    return need().layers_for_scripts();
}

int CanvasCommands::need_layer(int i) {
    const int count = need().layers().size();
    if (i < 0 || i >= count) throw CommandError("layer index " + std::to_string(i) + " out of range 0-" + std::to_string(count - 1));
    return i;
}

void CanvasCommands::paint(const char* op, Object about, const What& what) {
    paint::TextureDocument& t = need();
    change();
    const paint::Surface surface = t.surface();
    what(t.canvas(), surface, [&](int x, int y, Color c) {
        if (!surface.allows(x, y) || t.canvas().at(x, y) == c) return 0;
        t.canvas().put(x, y, c);
        return 1;
    });
    trace_.note(op, std::move(about));
}

void CanvasCommands::set_pixels(const Ints& flat) {
    check_flat(flat);
    paint("canvas_set_pixels", {{"pixels", numbers(flat)}}, [&](Pixels&, const paint::Surface&, const Writer& write) { write_flat(flat, write); });
}

void CanvasCommands::fill(const std::optional<Ints>& rect, const Ints& color) {
    const Color c = color_of(color);
    const auto at = box_of(rect);
    Object op{{"color", numbers(color)}};
    if (rect) op.emplace_back("rect", numbers(*rect));
    paint("canvas_fill", std::move(op),
          [&](Pixels& p, const paint::Surface&, const Writer& write) { draw_rectangle(write, at.value_or(Box{0, 0, p.width(), p.height()}), c, true); });
}

void CanvasCommands::rect(const std::optional<Ints>& rect, const Ints& color, bool filled) {
    const Color c = color_of(color);
    const Box at = need_box(rect);
    Object op{{"rect", numbers(*rect)}, {"color", numbers(color)}};
    if (filled) op.emplace_back("filled", true);
    paint("canvas_rect", std::move(op), [&](Pixels&, const paint::Surface&, const Writer& write) { draw_rectangle(write, at, c, filled); });
}

void CanvasCommands::ellipse(const std::optional<Ints>& rect, const Ints& color, bool filled) {
    const Color c = color_of(color);
    const Box in = need_box(rect);
    Object op{{"rect", numbers(*rect)}, {"color", numbers(color)}};
    if (filled) op.emplace_back("filled", true);
    paint("canvas_ellipse", std::move(op), [&](Pixels&, const paint::Surface&, const Writer& write) { draw_ellipse(write, in, c, filled); });
}

void CanvasCommands::outline(bool inside, const std::optional<Ints>& color) {
    const auto c = color ? std::optional(color_of(*color)) : std::nullopt;
    Object op;
    if (inside) op.emplace_back("inside", true);
    if (color) op.emplace_back("color", numbers(*color));
    paint("canvas_outline", std::move(op), [&](Pixels& p, const paint::Surface&, const Writer& write) { draw_outline(p, write, inside, c); });
}

void CanvasCommands::paint_grid(const std::vector<std::string>& rows, const std::vector<std::pair<std::string, std::string>>& legend, Point at, bool clear_dots) {
    if (rows.empty()) throw CommandError("rows must be a non-empty list of strings");
    Object glyphs;
    for (const auto& [glyph, color] : legend) glyphs.emplace_back(glyph, color);
    Object op{{"rows", Array(rows.begin(), rows.end())}, {"legend", std::move(glyphs)}};
    if (at.x != 0) op.emplace_back("x", at.x);
    if (at.y != 0) op.emplace_back("y", at.y);
    if (clear_dots) op.emplace_back("clear_dots", true);
    std::vector<agent::PixelWrite> writes;
    try {
        // A blank row counts, but would be left out of the list: what is between two of them goes by itself.
        const auto is_blank = [](const std::string& row) { return blank(row); };
        for (auto from = std::ranges::find_if_not(rows, is_blank); from != rows.end();) {
            const auto to = std::find_if(from, rows.end(), is_blank);
            Value some = op;
            some.set("rows", Array(from, to));
            some.set("y", at.y + static_cast<int>(from - rows.begin()));
            for (const agent::PixelWrite& w : agent::pixel_grid(some)) writes.push_back(w);
            from = std::find_if_not(to, rows.end(), is_blank);
        }
    } catch (const agent::Refusal& e) {
        throw CommandError(e.what());
    }
    paint("canvas_paint_grid", std::move(op), [&](Pixels&, const paint::Surface&, const Writer& write) {
        for (const agent::PixelWrite& w : writes) write(w.x, w.y, w.color);
    });
}

void CanvasCommands::line(Point from, Point to, const Ints& color) {
    const Color c = color_of(color);
    paint("canvas_line", {{"from", pair(from.x, from.y)}, {"to", pair(to.x, to.y)}, {"color", numbers(color)}},
          [&](Pixels&, const paint::Surface&, const Writer& write) { draw_line(write, from, to, c); });
}

void CanvasCommands::flood(Point at, const Ints& color) {
    const Color c = color_of(color);
    paint("canvas_flood", {{"at", pair(at.x, at.y)}, {"color", numbers(color)}},
          [&](Pixels& p, const paint::Surface& on, const Writer& write) { draw_flood(p, write, [&](int x, int y) { return on.allows(x, y); }, at, c); });
}

void CanvasCommands::noise(const NoiseWish& wish) {
    const paint::NoiseSettings s = wish.settings();
    Object op;
    wish.note(op);
    paint("canvas_noise", std::move(op), [&](Pixels&, const paint::Surface& on, const Writer&) { apply_noise(on, s); });
}

void CanvasCommands::add_layer(const Text& name) {
    if (!name || blank(*name)) throw CommandError("layer name is required");
    paint::TextureDocument& t = need();
    change().insert(t.layers().size(), {*name, std::make_shared<Pixels>(t.width(), t.height())});
    trace_.note("canvas_add_layer", {{"name", *name}});
}

void CanvasCommands::remove_layer(int i) {
    need_layer(i);
    if (need().layers().size() <= 1) throw CommandError("cannot remove the last layer");
    change().remove(i);
    trace_.note("canvas_remove_layer", {{"index", i}});
}

void CanvasCommands::move_layer(int from, int to) {
    need_layer(from), need_layer(to);
    change().move(from, to);
    trace_.note("canvas_move_layer", {{"from", from}, {"to", to}});
}

void CanvasCommands::duplicate_layer(int i) {
    need_layer(i);
    paint::Layer copy = change().at(i);
    copy.name += " (Copy)";
    copy.pixels = std::make_shared<Pixels>(*copy.pixels);
    copy.pixels->mask.reset();
    change().insert(i + 1, std::move(copy));
    trace_.note("canvas_duplicate_layer", {{"index", i}});
}

void CanvasCommands::merge_down(int i) {
    need_layer(i);
    if (i == 0) throw CommandError("layer 0 has nothing below it to merge onto");
    change().merge_down(i);
    trace_.note("canvas_merge_down", {{"index", i}});
}

void CanvasCommands::set_layer(int i, const Flag& active, const Flag& visible, const Text& name, const Number& opacity) {
    need_layer(i);
    if (!active && !visible && !name && !opacity) throw CommandError("pass at least one of active, visible, name, opacity");
    if (opacity && (*opacity < 0 || *opacity > 1)) throw CommandError("opacity must be in 0..1, got " + shown(*opacity));
    paint::LayerStack& layers = change();
    if (name) layers.rename(i, *name);
    if (visible) layers.show(i, *visible);
    if (opacity) layers.set_opacity(i, *opacity);
    if (active && *active) layers.activate(i);
    Object op{{"index", i}};
    if (active) op.emplace_back("active", *active);
    if (visible) op.emplace_back("visible", *visible);
    if (name) op.emplace_back("name", *name);
    if (opacity) op.emplace_back("opacity", number(*opacity));
    trace_.note("canvas_set_layer", std::move(op));
}

void CanvasCommands::export_png(const Text& path) {
    need();
    if (!path || blank(*path)) throw CommandError("export path is required");
    const fs::path file = from_utf8(*path);
    if (!file.is_absolute()) throw CommandError("relative export path '" + *path + "' needs a working directory", "canvas exports run live — use an absolute path");
    exports_.push_back(file.lexically_normal());
    trace_.note("canvas_export_png", {{"path", *path}});
}

std::vector<std::string> CanvasCommands::write_files() {
    std::vector<std::string> out;
    for (const fs::path& file : exports_) {
        const std::string path = to_utf8(file);
        if (!write_file(file, paint::write_png(*need().layers().composite()))) throw CommandError("Failed to write " + path, "check the directory exists and is writable");
        out.push_back(path);
    }
    exports_.clear();
    return out;
}

Value CanvasCommands::info() {
    const paint::LayerStack& l = need().layers();
    return Object{{"width", l.width()}, {"height", l.height()}, {"layerCount", l.size()}, {"activeLayer", l.active_index()}, {"activeLayerName", l.active().name}};
}

Value CanvasCommands::layers() {
    const paint::LayerStack& l = need().layers();
    Array out;
    for (int i = 0; i < l.size(); ++i) {
        out.push_back(Object{{"index", i}, {"name", l.at(i).name}, {"visible", l.at(i).visible}, {"opacity", number(l.at(i).opacity)}, {"active", i == l.active_index()}});
    }
    return out;
}

Value CanvasCommands::describe(const Whole& layer, const std::optional<Ints>& rect, int tolerance, int max_colors, bool rle, bool hex) {
    paint::TextureDocument& t = need();
    const Pixels& p = !layer ? t.canvas() : *layer < 0 ? *t.layers().composite() : *t.layers().at(need_layer(*layer)).pixels;
    const Box at = box_of(rect).value_or(Box{0, 0, p.width(), p.height()});
    if (at.x < 0 || at.y < 0 || static_cast<std::int64_t>(at.x) + at.w > p.width() || static_cast<std::int64_t>(at.y) + at.h > p.height()) {
        throw CommandError("rect " + std::to_string(at.w) + "x" + std::to_string(at.h) + " at (" + std::to_string(at.x) + "," + std::to_string(at.y) + ") exceeds the " +
                           std::to_string(p.width()) + "x" + std::to_string(p.height()) + " canvas");
    }
    try {
        return describe_pixels(p, at, agent::PixelTextOptions::of(Object{{"tolerance", tolerance}, {"max_colors", max_colors}, {"rle", rle}, {"hex", hex}}));
    } catch (const agent::Refusal& e) {
        throw CommandError(e.what());
    }
}

Value CanvasCommands::region(const Box& at) { return region_of(need().canvas(), at, "canvas"); }

void CanvasCommands::finish() {
    if (!before_) return;
    paint::TextureDocument* const t = texture_.get();
    t->push({"Run Script (canvas)", [t, before = *std::move(before_)] { put_back(*t, before); }, [t, after = keep(*t)] { put_back(*t, after); }, {}});
    before_.reset();
}

void CanvasCommands::roll_back() {
    if (before_) put_back(*texture_, *before_);
    before_.reset();
}

}  // namespace mason::editor::script
