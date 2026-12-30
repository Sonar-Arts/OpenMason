// What the editor paints of a UI document (apps/editor uidoc/; OpenMason #210) against the pictures that engine-ui's tests keep of the Java
// host's: text, buttons, sprites, a clip at fixed times. Not one pixel may differ (with text: on Linux). Skipped without the painting library.

#include "core/files.hpp"
#include "json.hpp"
#include "omformat/omo.hpp"
#include "uidoc/picture.hpp"

#include <cstdio>
#include <cstdlib>
#include <filesystem>

namespace cenda::omformat::import::detail {
std::vector<std::byte> encode_png(const unsigned char* pixels, int width, int height, int channels);
}

using namespace mason::editor;
using namespace mason::editor::uidoc;

namespace {

int failures = 0;
#define CHECK(cond)                                                         \
    do {                                                                    \
        if (!(cond)) {                                                      \
            std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                     \
        }                                                                   \
    } while (0)

const fs::path kDocuments = UI_DOCUMENTS;
constexpr std::uint32_t kBlack = 0xFF000000;
// The kept pictures have text as FreeType draws it. Elsewhere those with text are painted all the same, but not compared.
#ifdef __linux__
constexpr bool kSameText = true;
#else
constexpr bool kSameText = false;
#endif

HostLook house() {
    static const Typeface face = typeface_from(read_file(kDocuments.parent_path() / "fonts/Minecraft.ttf").value());
    return {.typeface = face};
}

// --- Documents ----------------------------------------------------------------------------------------------------

struct N {
    ui::Node node;

    N(std::string id, std::string type) {
        node.id = std::move(id);
        node.type = std::move(type);
    }
    N& cls(std::string c) { return node.classes.push_back(std::move(c)), *this; }
    N& prop(const std::string& key, ui::Value v) { return node.props[key] = std::move(v), *this; }
    N& style(std::initializer_list<std::pair<const char*, ui::Value>> values) {
        for (const auto& [key, v] : values) node.style[key] = v;
        return *this;
    }
    N& kids(std::initializer_list<N> all) {
        for (const N& n : all) node.children.push_back(std::make_shared<const ui::Node>(n.node));
        return *this;
    }
};
N box(std::string id) { return {std::move(id), "Box"}; }
N label(std::string id, std::string text) {
    N n{std::move(id), "Label"};
    n.prop("text", std::move(text));
    return n;
}

author::Archive screen(std::string id, const N& root) {
    author::Archive a;
    a.manifest.document_id = std::move(id);
    a.manifest.layout_semantics = "flex-1";
    a.document.root = std::make_shared<const ui::Node>(root.node);
    return a;
}

ui::ValueMap border(ui::ValueMap more, const char* color, int width) {
    more["border-color"] = color;
    for (const char* side : {"left", "top", "right", "bottom"}) more["border-" + std::string(side) + "-width"] = width;
    return more;
}

// A pause menu: a panel, a title, stone buttons with centred labels.
author::Archive menu() {
    N panel = box("panel").cls("panel").style({{"width", 300}, {"height", 330}, {"align-items", "center"}, {"justify-content", "center"}, {"row-gap", 12}});
    panel.kids({label("title", "GAME PAUSED").cls("title")});
    const std::pair<const char*, const char*> buttons[] = {{"resume_game", "Resume Game"}, {"statistics", "Statistics"}, {"settings", "Settings"}, {"quit_to_menu", "Quit to Menu"}};
    for (const auto& [id, text] : buttons) panel.kids({N(id, "Button").cls("menu-button").kids({label(std::string(id) + "_text", text).cls("button-text")})});
    author::Archive a = screen("t:ui/visual_menu", box("root")
        .style({{"width", "100%"}, {"height", "100%"}, {"justify-content", "center"}, {"align-items", "center"}, {"background-color", "#203040"}}).kids({panel}));
    ui::Sheet sheet;
    sheet.id = "menu";
    ui::ValueMap frame = border({{"background-color", "#4E4E4EF0"}, {"border-radius", 4}}, "#1F1F1F", 2);
    sheet.rules = {{".panel", std::move(frame), {}},
                   {".title", {{"font-size", 30}, {"color", "#FFDC64"}, {"margin-bottom", 8}}, {}},
                   {".menu-button", {{"width", 220}, {"height", 44}, {"align-items", "stretch"}}, {}},
                   {".button-text", {{"flex-grow", 1}, {"text-align", "center"}}, {}}};
    a.styles["menu"] = sheet;
    a.document.style_sheets = {"menu"};
    return a;
}

author::Archive text() {
    N col = box("col").style({{"padding-left", 8}, {"padding-top", 8}, {"row-gap", 6}, {"align-items", "flex-start"}});
    for (const int size : {12, 20, 36}) {
        const std::string s = std::to_string(size);
        col.kids({label("size" + s, "Stonebreak " + s + "px").style({{"font-size", size}})});
    }
    for (const char* align : {"left", "center", "right"}) {
        N frame = box("frame_" + std::string(align)).style({{"width", 240}, {"height", 28}});
        frame.node.style = border(frame.node.style, "#808080", 1);
        col.kids({frame.kids({label("align_" + std::string(align), align).style({{"flex-grow", 1}, {"text-align", align}})})});
    }
    col.kids({box("baseline").style({{"flex-direction", "row"}, {"align-items", "baseline"}, {"column-gap", 6}})
                  .kids({label("b1", "Base").style({{"font-size", 14}}), label("b2", "Line").style({{"font-size", 32}}),
                         label("b3", "Up").style({{"font-size", 20}, {"color", "#FFCC55"}})})});
    return screen("t:ui/visual_text", box("root").style({{"background-color", "#101418"}}).kids({col}));
}

author::Archive card() {
    N c = box("card").style({{"width", 140}, {"height", 70}, {"background-color", "#3060C0"}, {"border-radius", 6}, {"align-items", "center"}, {"justify-content", "center"}});
    c.node.style = border(c.node.style, "#FFFFFF", 2);
    c.kids({label("title", "Stonebreak").style({{"color", "#FFFFFF"}, {"font-size", 20}})});
    return screen("t:ui/anim_fixture", box("root")
        .style({{"width", "100%"}, {"height", "100%"}, {"background-color", "#101418"}, {"align-items", "center"}, {"justify-content", "center"}}).kids({c}));
}

ui::Clip intro() {
    using Curve = ui::Easing::Curve;
    const auto track = [](const char* property, ui::Value from, Curve ease, double end, ui::Value to) {
        return ui::AnimTrack{"card", property, {{0, std::move(from), {ease}}, {end, std::move(to), {}}}};
    };
    ui::Clip c;
    c.id = "intro";
    c.duration = 1;
    c.tracks = {track("style:opacity", 0, Curve::kOut, 0.5, 1), track("style:translate-y", 30, Curve::kOut, 1, 0), track("style:scale", 0.6, Curve::kInOut, 1, 1),
                track("style:rotate", -20, Curve::kOut, 1, 0), track("style:background-color", "#3060C0FF", Curve::kLinear, 1, "#C08030FF")};
    return c;
}

// --- Sprites --------------------------------------------------------------------------------------------------------

constexpr const char *kTexture = "t:ui/textures/frame", *kSheet = "t:ui/sprites/frame";

std::vector<std::byte> png(const std::function<std::uint32_t(int, int)>& argb) {
    std::vector<unsigned char> pixels;
    for (int y = 0; y < 12; ++y) for (int x = 0; x < 12; ++x) for (const int shift : {16, 8, 0, 24}) pixels.push_back(static_cast<unsigned char>(argb(x, y) >> shift));
    return cenda::omformat::import::detail::encode_png(pixels.data(), 12, 12, 4);
}

// Two layers: a frame of 3 px corners and edges, and a translucent glaze over its right half.
author::Bytes frame_texture() {
    cenda::omformat::omo::omt::Texture t;
    t.width = t.height = 12;
    t.layers.push_back({"base", true, 1, "layer_0.png", png([](int x, int y) -> std::uint32_t {
        const bool left = x < 3, right = x >= 9, top = y < 3, bottom = y >= 9;
        if (top && left) return 0xFFFF0000;
        if (top && right) return 0xFF00FF00;
        if (bottom && left) return 0xFFFFFF00;
        if (bottom && right) return 0xFFFF00FF;
        return left || right || top || bottom ? 0xFF0000FF : 0xFF808080;
    })});
    t.layers.push_back({"glaze", true, 0.75f, "layer_1.png", png([](int x, int) -> std::uint32_t { return x >= 6 ? 0x9020C040 : 0; })});
    const std::vector<std::byte> file = cenda::omformat::omo::omt::write(t);
    return author::Bytes(std::string(reinterpret_cast<const char*>(file.data()), file.size()));
}

author::Bytes frame_sheet() {
    const auto sprite = [](const char* name, int x, int y, int w, int h) {
        author::SheetSprite s;
        s.name = name;
        s.x = x, s.y = y, s.w = w, s.h = h;
        return s;
    };
    author::SheetSprite panel = sprite("panel", 0, 0, 12, 12), hollow = sprite("hollow", 0, 0, 12, 12), pixel = sprite("pixel", 0, 0, 6, 6), smooth = sprite("smooth", 0, 0, 12, 12),
                        tinted = sprite("tinted", 3, 3, 6, 6), blink = sprite("blink", 0, 0, 3, 3);
    panel.slice = hollow.slice = {3, 3, 3, 3};
    hollow.edges = ui::SheetFill::kTile;
    hollow.center = ui::SheetFill::kHidden;
    pixel.scale = ui::SheetScale::kInteger;
    smooth.sampling = ui::SheetSampling::kLinear;
    tinted.tint = "#80C0FF";
    tinted.opacity = 0.6;
    blink.logical_width = blink.logical_height = 12;
    blink.frames = {{0, 0, 0.1}, {9, 0, 0.1}, {9, 9, 0.1}};
    blink.loop = ui::Loop::kPingPong;
    author::SpriteSheet s;
    s.texture = kTexture;
    s.width = s.height = 12;
    s.sprites = {blink, hollow, panel, pixel, smooth, tinted};
    const ui::Value json = author::write_sprites(s);
    return author::Bytes(author::write_json(json));
}

author::Archive sprites(const author::Bytes& texture, const author::Bytes& sheet) {
    const std::string of = std::string(kSheet) + "#";
    N row = box("row").style({{"flex-direction", "row"}, {"flex-wrap", "wrap"}, {"column-gap", 6}, {"row-gap", 6}, {"padding-left", 6}, {"padding-top", 6}, {"align-items", "flex-start"}});
    int i = 0;
    for (const auto& [w, h] : {std::pair(12, 12), std::pair(40, 24), std::pair(90, 36)}) {
        const std::string n = std::to_string(i++);
        row.kids({box("panel" + n).style({{"width", w}, {"height", h}, {"background-image", of + "panel"}}),
                  box("hollow" + n).style({{"width", w + 7}, {"height", h + 5}, {"background-image", of + "hollow"}})});
    }
    row.kids({N("pixel", "Image").prop("source", of + "pixel").style({{"width", 31}, {"height", 31}}),
              box("smooth").style({{"width", 37}, {"height", 29}, {"background-image", of + "smooth"}}),
              box("tinted").style({{"width", 24}, {"height", 24}, {"background-color", "#404040"}, {"background-image", of + "tinted"}}),
              N("blink", "Image").prop("source", of + "blink"), N("whole", "Image").prop("source", kTexture).style({{"width", 36}, {"height", 36}})});
    author::Archive a = screen("t:ui/sprite_showcase", box("root").style({{"background-color", "#182028"}}).kids({row}));
    a.manifest.features = {"ui-sprites"};
    const auto shared = [](const char* id, ui::DependencyKind kind, const author::Bytes& bytes) {
        author::Dependency d;
        d.id = id;
        d.kind = kind;
        d.sha256 = bytes.sha256();
        return d;
    };
    a.dependencies.rows = {shared(kSheet, ui::DependencyKind::kSprites, sheet), shared(kTexture, ui::DependencyKind::kTexture, texture)};
    a.dependencies.rows[0].requires_ids = {kTexture};
    return a;
}

// --- Comparing ---------------------------------------------------------------------------------------------------------

void compare(const std::string& name, const cenda::omformat::RgbaImage& now) {
    const std::string file = read_file(kDocuments / "runtime/visual" / (name + ".png")).value();
    cenda::omformat::RgbaImage kept;
    CHECK(cenda::omformat::decode_image(std::as_bytes(std::span(file)), kept) && kept.width == now.width && kept.height == now.height);
    if (kept.pixels.size() != now.pixels.size() || (!kSameText && !name.starts_with("sprites"))) return;
    int differing = 0;
    for (std::size_t i = 0; i < now.pixels.size(); i += 4) differing += !std::equal(&now.pixels[i], &now.pixels[i] + 4, &kept.pixels[i]);
    if (differing == 0) return;
    std::fprintf(stderr, "%s: %d pixels differ\n", name.c_str(), differing);
    ++failures;
    if (const char* folder = std::getenv("UIDOC_PICTURES")) {
        const auto png_file = cenda::omformat::import::detail::encode_png(now.pixels.data(), now.width, now.height, 4);
        write_file(fs::path(folder) / (name + ".png"), {reinterpret_cast<const char*>(png_file.data()), png_file.size()});
    }
}

ArchivePtr shared(author::Archive a) { return std::make_shared<const author::Archive>(std::move(a)); }

void still(const std::string& name, author::Archive a, float width, float height, float scale) {
    Screen s(shared(std::move(a)), {.look = house()});
    compare(name, picture_of(s, {width, height, scale, 1}, kBlack));
    for (const ui::Diagnostic& d : s.diagnostics()) std::fprintf(stderr, "%s: %s\n", name.c_str(), d.message.c_str());
    CHECK(s.diagnostics().empty() && s.assets().findings().empty());
}

cenda::omformat::RgbaImage at(double step, int steps) {
    Screen s(shared(card()), {.look = house()});
    constexpr ui::Metrics kFrame{240, 160, 1, 1};
    picture_of(s, kFrame, kBlack);  // the clip starts at UI time 0, after the first layout
    s.play(0, intro());
    for (int i = 0; i < steps; ++i) s.frame(step);
    CHECK(s.clock() == step * steps && s.diagnostics().empty());
    return picture_of(s, kFrame, kBlack);
}

void clip() {
    compare("anim_t000", at(0, 0));
    compare("anim_t025", at(0.25, 1));
    const auto once = at(0.5, 1);
    compare("anim_t050", once);
    compare("anim_t100", at(1, 1));
    CHECK(at(1 / 64.0, 32).pixels == once.pixels && at(1 / 8.0, 4).pixels == once.pixels);
}

void sheet(const std::string& name, float width, float height, float scale) {
    const author::Bytes texture = frame_texture(), regions = frame_sheet();
    author::AssetSource project{"project", ui::AssetOrigin::kProject, {}, [&](const std::string& id, ui::DependencyKind, const std::string&) -> std::optional<author::Found> {
        if (id == kTexture) return author::Found{texture, "textures/frame.omt"};
        return id == kSheet ? std::optional(author::Found{regions, "sprites/frame.sprites.json"}) : std::nullopt;
    }};
    Screen s(shared(sprites(texture, regions)), {.sources = {project}, .look = house()});
    s.frame(0.15);  // "blink" shows its second frame
    compare(name, picture_of(s, {width, height, scale, 1}, kBlack));
    for (const ui::Finding& f : s.assets().findings()) std::fprintf(stderr, "%s\n", f.message.c_str());
    CHECK(s.assets().findings().empty());
}

}  // namespace

int main() {
    if (!paint_problem().empty()) {
        std::printf("skipped: %s\n", paint_problem().c_str());
        return 0;
    }
    try {
        still("menu_x1", menu(), 480, 400, 1);
        still("menu_x1_5", menu(), 720, 600, 1.5f);
        still("text_metrics", text(), 320, 300, 1);
        clip();
        sheet("sprites_x1", 240, 140, 1);
        sheet("sprites_x1_25", 300, 175, 1.25f);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "%s\n", e.what());
        return 1;
    }
    return failures == 0 ? 0 : 1;
}
