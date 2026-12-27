// The native painter against the Java one: the documents of fixtures/ui/paint/golden.bin (written by the
// PaintGoldenGen beside it, which paints with the real UiPainter) must come out the same to the last pixel. Then what a
// picture does not show: how often the host is asked, restored canvases, the caches.
//
//   ui_paint [golden.bin [folder of <scene>.<frame>.png]]   with a frame's picture the count of wrong pixels is exact
#include "ui_looks.hpp"
#include "ui_paint.hpp"

#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>

using namespace mason::ui;

namespace {

int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); ++failures; } } while (0)

const std::string kFixtures = UI_PAINT_FIXTURES, kFonts = UI_PAINT_FONTS;

std::vector<uint8_t> read_file(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

// --- Reading values -----------------------------------------------------------------------------------------------

const Value& at(const Value& v, std::string_view key) {
    static const Value kNone;
    const Value* f = v.field(key);
    return f == nullptr ? kNone : *f;
}
const Array& items(const Value& v) {
    static const Array kNone;
    return v.array() == nullptr ? kNone : *v.array();
}
const Object& fields(const Value& v) {
    static const Object kNone;
    return v.object() == nullptr ? kNone : *v.object();
}
double number(const Value& v) { return v.number() == nullptr ? 0 : *v.number(); }
float real(const Value& v) { return static_cast<float>(number(v)); }
int whole(const Value& v) { return static_cast<int>(number(v)); }
const std::string& text(const Value& v) {
    static const std::string kNone;
    return v.string() == nullptr ? kNone : *v.string();
}
std::vector<std::string> texts(const Value& v) {
    std::vector<std::string> out;
    for (const Value& s : items(v)) out.push_back(text(s));
    return out;
}

std::string hex(uint32_t v, bool padded = false) {
    char out[16];
    std::snprintf(out, sizeof out, padded ? "%08x" : "%x", v);
    return out;
}
std::string hex(float v) {
    uint32_t bits = 0;
    std::memcpy(&bits, &v, sizeof bits);
    return hex(bits);
}
uint32_t mix(uint32_t h, uint32_t v) { return (h ^ v) * 0x01000193u; }
constexpr uint32_t kHashStart = 0x811C9DC5u;

struct Destroy {
    void operator()(mp_object* o) const { mp_object_destroy(o); }
    void operator()(mp_surface* s) const { mp_surface_destroy(s); }
};
using ObjectPtr = std::unique_ptr<mp_object, Destroy>;
using SurfacePtr = std::unique_ptr<mp_surface, Destroy>;

double address(const ObjectPtr& o) { return static_cast<double>(reinterpret_cast<uintptr_t>(o.get())); }

// --- The host of the scenes: the twin of PaintGoldenHost.java --------------------------------------------------------

struct Goldens {
    Value file;
    std::map<std::string, ObjectPtr> textures, fonts;
    ObjectPtr house_font;

    explicit Goldens(const std::string& path) {
        const std::vector<uint8_t> bytes = read_file(path);
        std::size_t position = 0;
        file = decode(bytes, position, kDocumentDepth);
        for (const auto& [id, t] : fields(at(file, "textures"))) {
            std::vector<uint8_t> rgba;
            const std::string& digits = text(at(t, "rgba"));
            for (std::size_t i = 0; i < digits.size(); i += 2) rgba.push_back(static_cast<uint8_t>(std::stoi(digits.substr(i, 2), nullptr, 16)));
            const int w = whole(at(t, "w")), h = whole(at(t, "h"));
            textures[id].reset(mp_image_from_pixels(rgba.data(), w, h, w * 4, MP_RGBA_UNPREMUL));
        }
        for (const auto& [id, name] : fields(at(file, "fonts"))) fonts[id] = load_font(text(name));
        house_font = load_font("Minecraft.ttf");
    }

    static ObjectPtr load_font(const std::string& name) {
        const std::vector<uint8_t> bytes = read_file(kFonts + "/" + name);
        return ObjectPtr(mp_typeface_from_data(bytes.data(), static_cast<int64_t>(bytes.size())));
    }

    // The fixture's picture with the texture's address in place of its name.
    Value image(const std::string& component, const std::string& reference) const {
        const Value* v = at(file, "images").field(component + "|" + reference);
        if (v == nullptr) v = at(file, "images").field("|" + reference);
        if (v == nullptr) return {};
        Object out = *v->object();
        for (Field& f : out) if (f.first == "texture") f.second = address(textures.at(*f.second.string()));
        return out;
    }
    Value font(const std::string& reference) const {
        const auto it = fonts.find(reference);
        return it == fonts.end() ? Value() : Value(address(it->second));
    }
    sk_sp<SkTypeface> house_face() const { return *mason::paint::get<sk_sp<SkTypeface>>(house_font.get()); }
};

HostAnswer draw_for_host(Painter& painter, mp_surface& surface, const HostDraw& d, std::string& problem) {
    SkCanvas& c = *surface.canvas();
    const Rect& r = d.rect;
    const bool stripes = d.name == "t:stripes" || d.name == "stripes";
    if (d.kind == HostDraw::Kind::kSurface && stripes) {
        for (float y = 0; y + 2 * d.scale < r.height; y += 5 * d.scale) fill_rect(c, {r.x, r.y + y, r.width, 2 * d.scale}, 0x9030A0E0);
    } else if (d.kind == HostDraw::Kind::kSymbol && d.name == "t:dot") {
        const auto dot = [&](float shift, uint32_t color) {
            if (color >> 24 != 0) c.drawCircle(r.x + shift + r.width / 2, r.y + shift + r.height / 2, std::min(r.width, r.height) / 3, paint_of(color));
        };
        dot(1, d.shadow);
        dot(0, d.color);
    } else if (d.kind == HostDraw::Kind::kWidget && d.name == "t:Slot") {
        fill_rounded(c, r, 4 * d.scale, 0xC0202838);
        painter.draw_provider(d.element);
        stroke_rect(c, {r.x + 1, r.y + 1, r.width - 2, r.height - 2}, 0xFFE0C060, 2);
    } else if (d.kind == HostDraw::Kind::kProvider && d.name == "t:box") {
        c.save();
        c.clipRect(sk(Rect{r.x, r.y, r.width * 0.75f, r.height}));
        c.translate(r.x, r.y);
        fill_rect(c, {0, 0, r.width, r.height}, 0x90FF8000);
        c.drawCircle(r.width / 2, r.height / 2, 6 * d.scale, paint_of(0xFF104020));
    } else if (d.kind == HostDraw::Kind::kProvider && d.name == "t:fail") {
        c.translate(5, 5);
        fill_rect(c, r, 0xFF00FFFF);
        problem = "java.lang.IllegalStateException: boom";
        return HostAnswer::kFailed;
    } else {
        return HostAnswer::kUnknown;
    }
    return HostAnswer::kDone;
}

// --- Scenes -----------------------------------------------------------------------------------------------------------------

FieldState field_state(const Value& v) {
    FieldState s;
    s.shown = utf16(text(at(v, "shown")));
    s.scroll_x = real(at(v, "scroll"));
    const auto range = [&](std::string_view key, std::size_t& start, std::size_t& end) {
        const Array& a = items(at(v, key));
        if (a.size() == 2) start = static_cast<std::size_t>(number(a[0])), end = static_cast<std::size_t>(number(a[1]));
        return a.size() == 2;
    };
    range("selection", s.selection_start, s.selection_end);
    s.composing = range("preedit", s.preedit_start, s.preedit_end);
    if (const double* caret = at(v, "caret").number()) s.caret = static_cast<std::size_t>(*caret);
    return s;
}

// The surface as 0xRRGGBBAA, premultiplied.
std::vector<uint32_t> pixels(mp_surface& s) {
    int32_t w = 0, h = 0, bgra = 0;
    mp_surface_info(&s, &w, &h, nullptr, &bgra);
    std::vector<uint8_t> bytes(static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4);
    mp_surface_read_pixels(&s, bytes.data(), static_cast<int64_t>(bytes.size()));
    std::vector<uint32_t> out(bytes.size() / 4);
    for (std::size_t i = 0; i < out.size(); i++) {
        const uint8_t* p = &bytes[i * 4];
        out[i] = static_cast<uint32_t>(p[bgra != 0 ? 2 : 0]) << 24 | static_cast<uint32_t>(p[1]) << 16 | static_cast<uint32_t>(p[bgra != 0 ? 0 : 2]) << 8 | p[3];
    }
    return out;
}

// Glyphs and curves are the same only where the goldens were made: FreeType, and Skia's x86 rasterizer.
#if defined(__linux__) && defined(__x86_64__)
constexpr bool kComparePixels = true;
#else
constexpr bool kComparePixels = false;
#endif

constexpr std::size_t kTile = 64;

// Eight hex digits per 64 px tile, row by row.
std::string tile_hashes(const std::vector<uint32_t>& got, std::size_t w, std::size_t h) {
    std::string out;
    for (std::size_t ty = 0; ty < h; ty += kTile) {
        for (std::size_t tx = 0; tx < w; tx += kTile) {
            uint32_t hash = kHashStart;
            for (std::size_t y = ty; y < std::min(ty + kTile, h); y++) for (std::size_t x = tx; x < std::min(tx + kTile, w); x++) hash = mix(hash, got[y * w + x]);
            out += hex(hash, true);
        }
    }
    return out;
}

// How many pixels differ: none when every tile's hash fits; else counted in the frame's picture, or whole tiles without one.
int differing(const mp_surface& surface, const std::vector<uint32_t>& got, const std::string& tiles, const std::string& picture) {
    const auto w = static_cast<std::size_t>(surface.width), h = static_cast<std::size_t>(surface.height);
    const std::string now = tile_hashes(got, w, h);
    int count = 0;
    std::size_t tile = 0;
    for (std::size_t ty = 0; ty < h; ty += kTile) {
        for (std::size_t tx = 0; tx < w; tx += kTile, tile++) {
            if (tiles.compare(tile * 8, 8, now, tile * 8, 8) != 0) count += static_cast<int>((std::min(ty + kTile, h) - ty) * (std::min(tx + kTile, w) - tx));
        }
    }
    const std::vector<uint8_t> png = read_file(picture);
    if (count == 0 || png.empty()) return count;
    std::vector<uint8_t> rgba(w * h * 4);
    int32_t pw = 0, ph = 0;
    if (mp_decode_pixels(png.data(), static_cast<int64_t>(png.size()), MP_RGBA_UNPREMUL, &pw, &ph, rgba.data(), static_cast<int64_t>(rgba.size())) != MP_OK) return count;
    int exact = 0;
    for (std::size_t i = 0; i < w * h; i++) {
        const uint8_t* p = &rgba[i * 4];
        const uint32_t argb = static_cast<uint32_t>(p[3]) << 24 | static_cast<uint32_t>(p[0]) << 16 | static_cast<uint32_t>(p[1]) << 8 | p[2];
        exact += mp_surface_color_at(&surface, static_cast<int32_t>(i % w), static_cast<int32_t>(i / w)) != argb;
    }
    return std::max(exact, 1);
}

struct Totals {
    int scenes = 0, frames = 0, bad = 0;
    long differing = 0, pixels = 0;
};

void scene(const Goldens& g, const Value& s, const std::string& pictures, bool verbose, Totals& totals) {
    const std::string& name = text(at(s, "name"));
    const Array& size = items(at(s, "size"));
    const float w = real(size[0]), h = real(size[1]), scale = real(size[2]);
    std::map<std::string, int> asked;
    Assets assets([&](const std::string& component, const std::string& reference) {
        asked["image " + component + "|" + reference]++;
        return g.image(component, reference);
    }, [&](const std::string& component, const std::string& reference) {
        asked["font " + component + "|" + reference]++;
        return g.font(reference);
    });
    Texts texts_of(assets);
    texts_of.set_typeface(g.house_face());
    texts_of.text_scale = real(at(s, "textScale"));
    Context context;
    context.widgets = WidgetTable::read(at(g.file, "widgets"));
    context.component = [&](const std::string& id) {
        const Value* v = at(s, "components").field(id);
        return v == nullptr ? nullptr : read_document(*v);
    };
    context.measure = [&](const Element& e, float mw, MeasureMode wm, float mh, MeasureMode hm, float k) { return texts_of.measure(e, mw, wm, mh, hm, k); };
    context.baseline = [&](const Element& e, float bw, float bh, float k) { return texts_of.baseline(e, bw, bh, k); };
    Instance ui(read_document(items(at(g.file, "documents"))[static_cast<std::size_t>(number(at(s, "document")))]), context);

    const Value* frame = nullptr;
    std::vector<std::string> prepared, strings, names;
    std::vector<float> floats;
    PaintHost host;
    Painter* self = nullptr;
    host.draw = [&](mp_surface& surface, const HostDraw& d, std::string& problem) { return draw_for_host(*self, surface, d, problem); };
    host.prepare = [&](const HostDraw& d, std::string& problem) {
        if (d.name != "t:box" && d.name != "t:fail") return HostAnswer::kUnknown;
        prepared.push_back(d.element.key);
        problem = "java.lang.IllegalStateException: no context";
        return d.name == "t:fail" ? HostAnswer::kFailed : HostAnswer::kDone;
    };
    host.field = [&](const Element& e, const TextFieldGeometry&, const TextLine&) {
        const Value* v = at(*frame, "fields").field(e.key);
        return v == nullptr ? std::nullopt : std::optional(field_state(*v));
    };
    host.canvas = [&](const Element& e) -> std::optional<CanvasCommands> {
        const Value* v = at(s, "canvases").field(e.key);
        if (v == nullptr) return std::nullopt;
        floats.clear();
        for (const Value& f : items(at(*v, "floats"))) floats.push_back(real(f));
        strings = texts(at(*v, "strings"));
        names = texts(at(*v, "textures"));
        return CanvasCommands{floats, strings, names};
    };
    Painter painter(ui, assets, texts_of, host);
    painter.provider_widgets = {"t:Slot"};
    self = &painter;

    const SurfacePtr surface(mp_raster_create(static_cast<int>(w), static_cast<int>(h)));
    int worst = 0, index = 0;
    totals.scenes++;
    for (const Value& f : items(at(s, "frames"))) {
        frame = &f;
        ui.set_metrics({w, h, scale, 1});
        ui.update();
        for (Element* e : ui.elements()) {
            const Value& state = at(at(f, "elements"), e->key);
            e->set_enabled(!at(state, "disabled").is_true());
            const std::vector<std::string> on = texts(at(state, "states"));
            for (const char* one : {"hover", "active", "focus", "focus-visible", "invalid"}) e->set_state(one, std::ranges::find(on, one) != on.end());
            const Array& scroll = items(at(state, "scroll"));
            if (scroll.empty()) e->scroll_to(0, 0);
            else e->scroll_to(real(scroll[0]), real(scroll[1]));
            if (const Value& display = at(state, "display"); !display.is_null()) e->write_style("display", display);
        }
        const Array& pointer = items(at(f, "pointer"));
        if (pointer.empty()) ui.set_pointer(NAN, NAN);
        else ui.set_pointer(real(pointer[0]), real(pointer[1]));
        ui.update();

        uint32_t rects = kHashStart;
        for (const Element* e : ui.elements()) {
            for (const float v : {e->rect.x, e->rect.y, e->rect.width, e->rect.height}) for (const char c : hex(v) + " ") rects = mix(rects, static_cast<uint32_t>(c));
        }
        const bool placed = !kComparePixels || hex(rects, true) == text(at(f, "rects"));

        prepared.clear();
        painter.prepare();
        const bool ready = prepared == texts(at(f, "prepared"));

        mp_surface_clear(surface.get(), static_cast<uint32_t>(number(at(s, "backdrop"))));
        PaintFrame how{number(at(f, "clock")), at(s, "reducedMotion").is_true(), nullptr, real(at(s, "tooltipScale"))};
        const Value& tip = at(f, "tooltip");
        const Tooltip tooltip{nullptr, text(at(tip, "text")), {}, real(at(tip, "x")), real(at(tip, "y")), at(tip, "focus").is_true()};
        if (!tip.is_null()) how.tooltip = &tooltip;
        const NextChange next = painter.paint(*surface, how);
        CHECK(surface->canvas()->getSaveCount() == 1);
        const Array& due = items(at(f, "next"));
        const bool timed = due.empty() ? std::isinf(next.at)
            : next.at == number(due[0]) && (!kComparePixels || next.area == Rect{real(due[1]), real(due[2]), real(due[3]), real(due[4])});

        const std::vector<uint32_t> got = pixels(*surface);
        if (std::getenv("MASON_UI_REFREEZE") != nullptr) {  // fixtures/ui/refreeze.py reads this
            const std::string tiles = tile_hashes(got, static_cast<std::size_t>(surface->width), static_cast<std::size_t>(surface->height));
            if (tiles != text(at(f, "tiles")) || !placed) std::printf("REFREEZE\t%s\t%d\ttiles\t%s\nREFREEZE\t%s\t%d\trects\t%s\n", name.c_str(), index, tiles.c_str(), name.c_str(), index, hex(rects, true).c_str());
        }
        const int wrong = !kComparePixels ? 0
            : differing(*surface, got, text(at(f, "tiles")), pictures + "/" + name + "." + std::to_string(index) + ".png");
        if (wrong != 0 || !placed || !ready || !timed) {
            std::fprintf(stderr, "FAIL %s frame %d: %d pixels%s%s%s\n", name.c_str(), index, wrong, placed ? "" : ", layout", ready ? "" : ", prepared", timed ? "" : ", next change");
            failures++;
            totals.bad++;
        }
        worst = std::max(worst, wrong);
        totals.frames++;
        totals.differing += wrong;
        totals.pixels += static_cast<long>(got.size());
        index++;
    }
    static constexpr const char* kSeverities[] = {"ERROR", "WARNING", "INFO"};
    std::vector<std::string> findings;
    for (const Diagnostic& d : ui.diagnostics()) findings.push_back(std::string(kSeverities[static_cast<int>(d.severity)]) + " " + d.code + " " + d.element + ": " + d.message);
    std::vector<std::string> expected = texts(at(s, "findings"));
    std::ranges::sort(findings);
    std::ranges::sort(expected);
    if (kComparePixels && findings != expected) {  // what shows depends on text widths too
        std::fprintf(stderr, "FAIL %s: findings\n", name.c_str());
        for (const std::string& d : findings) std::fprintf(stderr, "  native %s\n", d.c_str());
        for (const std::string& d : expected) std::fprintf(stderr, "  java   %s\n", d.c_str());
        failures++;
    }
    for (const auto& [reference, times] : asked) if (times != 1) std::fprintf(stderr, "FAIL %s: asked %d times for %s\n", name.c_str(), times, reference.c_str()), failures++;
    if (verbose) std::printf("%-22s %4.0f x %3.0f  %d frame(s)  %d differing pixels\n", name.c_str(), static_cast<double>(w), static_cast<double>(h), index, worst);
}

// --- The pure parts -------------------------------------------------------------------------------------------------------------

void same(const char* what, std::size_t i, const std::string& got, const std::string& expected) {
    if (got == expected) return;
    failures++;
    std::fprintf(stderr, "FAIL %s %zu\n  native %s\n  java   %s\n", what, i, got.c_str(), expected.c_str());
}

void layouts(const Array& cases) {
    const MeasureText measure = [](std::string_view s, const TextStyle& style) {
        float w = 0;
        for (const char16_t c : utf16(s)) w += 5 + static_cast<float>(c % 7) * 0.3f + (style.bold ? 1.5f : 0);
        return w;
    };
    for (std::size_t i = 0; i < cases.size(); i++) {
        const Value& c = cases[i];
        const std::string& source = text(at(c, "text"));
        const float width = real(at(c, "width"));
        const TextRows rows = break_lines(at(c, "rich").is_true() ? parse_markup(source) : std::vector<TextSpan>{{{}, source}}, static_cast<WhiteSpace>(whole(at(c, "mode"))),
            width < 0 ? std::numeric_limits<float>::infinity() : width, whole(at(c, "max")), at(c, "ellipsis").is_true(), measure);
        std::string got = hex(rows.width);
        for (const TextRow& row : rows.lines) {
            got += "\n/" + hex(row.width);
            for (const TextRun& r : row.runs) {
                got += std::string("|") + (r.style.bold ? "b" : "") + (r.style.italic ? "i" : "") + (r.style.underline ? "u" : "") + (r.style.color ? hex(*r.style.color) : "")
                    + ":" + hex(r.x) + ":" + hex(r.width) + ":" + r.text;
            }
        }
        same("layout", i, got, text(at(c, "result")));
    }
}

void slices(const Array& cases) {
    for (std::size_t i = 0; i < cases.size(); i++) {
        const Array& c = *cases[i].array();
        Sprite s;
        s.w = whole(c[0]);
        s.h = whole(c[1]);
        s.slice = {whole(c[2]), whole(c[3]), whole(c[4]), whole(c[5])};
        s.edges = static_cast<SpriteFill>(whole(c[6]));
        s.center = static_cast<SpriteFill>(whole(c[7]));
        s.pivot_x = number(c[9]);
        s.pivot_y = 1 - s.pivot_x;
        std::string got;
        for (const Patch& p : lay_out_sprite(s, 2, 3, static_cast<ImageScale>(std::array{0, 1, 2, 3}[static_cast<std::size_t>(whole(c[8]))]), {real(c[10]), real(c[11]), real(c[12]), real(c[13])},
                                             real(c[14]), real(c[15]), c[16].is_true())) {
            const bool tiled = p.tile_x || p.tile_y;
            got += std::to_string(p.sx) + " " + std::to_string(p.sy) + " " + std::to_string(p.sw) + " " + std::to_string(p.sh);
            for (const float v : {p.to.x, p.to.y, p.to.width, p.to.height, tiled ? p.tile_kx : 0, tiled ? p.tile_ky : 0}) got += " " + hex(v);
            got += std::string(p.tile_x ? " x" : "") + (p.tile_y ? " y" : "") + "\n";
        }
        same("slice", i, got, text(c[17]));
    }
}

void sprite_times(const Array& cases) {
    for (std::size_t i = 0; i < cases.size(); i++) {
        const Array& c = *cases[i].array();
        std::vector<SpriteFrame> frames;
        for (const Value& d : items(c[0])) frames.push_back({0, 0, number(d)});
        const SpriteLoop loop = text(c[1]) == "once" ? SpriteLoop::kOnce : text(c[1]) == "loop" ? SpriteLoop::kLoop : SpriteLoop::kPingPong;
        const FrameTime t = frame_at(frames, loop, number(c[2]));
        same("sprite time", i, std::to_string(t.index) + " " + java_text(std::isinf(t.next) ? -1 : t.next), std::to_string(whole(c[3])) + " " + java_text(number(c[4])));
    }
}

void numbers(const Array& cases) {
    for (std::size_t i = 0; i < cases.size(); i++) {
        const Array& c = *cases[i].array();
        same("number", i, decimal(real(c[0]), whole(c[1])), text(c[2]));
    }
}

void fits(const Goldens& g, const Array& cases) {
    Assets assets({}, [&](const std::string&, const std::string& reference) { return g.font(reference); });
    Texts t(assets);
    t.set_typeface(g.house_face());
    Context context;
    context.widgets = WidgetTable::read(at(g.file, "widgets"));
    const auto field = [](const char* id, Object style) { return Object{{"id", id}, {"type", "TextField"}, {"style", std::move(style)}}; };
    Instance ui(read_document(Object{{"id", "f"}, {"kind", "screen"}, {"document", Object{{"root", Object{{"id", "r"}, {"type", "Box"},
        {"children", Array{field("f", {}), field("m", {{"font", "t:mono"}})}}}}}}}), context);
    ui.update();
    for (std::size_t i = 0; i < cases.size(); i++) {
        const Array& c = *cases[i].array();
        const TextLine line = t.text_line(*ui.find(text(c[0])), real(c[1]));
        const std::u16string s = utf16(text(c[2]));
        const auto shown = [](float advance, double index, float height, float ascent) {
            return java_text(advance) + " " + java_text(index) + " " + java_text(height) + " " + java_text(ascent);
        };
        same("line", i, shown(line.caret_x(s, static_cast<std::size_t>(whole(c[3]))), static_cast<double>(line.index_at(s, real(c[4]))), line.line_height, line.ascent),
             shown(real(c[5]), number(c[6]), real(c[7]), real(c[8])));
    }
}

// --- Beyond the goldens -------------------------------------------------------------------------------------------------------------

void per_element() {
    const std::shared_ptr<const Node> node = read_node(Object{{"id", "a"}, {"type", "Box"}});
    Widget box;
    box.type = "Box";
    box.accepts_children = true;
    Context context;
    context.widgets.widgets.emplace("Box", box);
    Instance ui(read_document(Object{{"id", "d"}, {"kind", "screen"}, {"document", Object{{"root", Object{{"id", "r"}, {"type", "Box"}}}}}}), context);
    PerElement<int> values;
    values[ui.root()] = 7;
    for (int i = 0; i < 1000; i++) {  // a new element never inherits a dead one's value, even at its address
        Element& e = ui.insert(ui.root(), 0, node);
        CHECK(values[e] == 0);
        values[e] = i + 1;
        ui.remove(e);
    }
    CHECK(values[ui.root()] == 7 && values.size() < 200);
}

void pictures_of_garbage() {
    CHECK(!Picture::read({}) && !Picture::read(Object{{"texture", 0}}) && !Picture::read("x"));
    CHECK(parse_markup("").size() == 1 && find_symbol("hand-point") == Symbol::kHandPoint && !find_symbol("smiley"));
}

}  // namespace

int main(int argc, char** argv) {
    const Goldens g(argc > 1 ? argv[1] : kFixtures + "/golden.bin");
    const std::string pictures = argc > 2 ? argv[2] : kFixtures;
    const Array& scenes = items(at(g.file, "scenes"));
    CHECK(!scenes.empty());
    Totals totals;
    for (const Value& s : scenes) scene(g, s, pictures, scenes.size() < 100, totals);
    layouts(items(at(g.file, "layouts")));
    slices(items(at(g.file, "slices")));
    sprite_times(items(at(g.file, "frames")));
    numbers(items(at(g.file, "numbers")));
    if (kComparePixels) fits(g, items(at(g.file, "fits")));
    per_element();
    pictures_of_garbage();
    std::printf("%d scenes, %d frames, %d of them wrong: %ld of %ld pixels differ\n", totals.scenes, totals.frames, totals.bad, totals.differing, totals.pixels);
    if (failures == 0) std::printf("ui_paint OK\n");
    return failures == 0 ? 0 : 1;
}
