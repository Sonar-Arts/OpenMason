// The ui-masonry house look, document fonts, game theme looks and sprite painting in a running document.
// A mechanical translation of the selected Java paint tests through ui_doc_rig.hpp.
#include "ui_doc_rig.hpp"

#include <algorithm>
#include <cmath>

using namespace doc_rig;

static constexpr int W = 161, H = 121;
static constexpr std::uint32_t BACKDROP = 0xFF000000u;
static constexpr std::uint32_t RED = 0xFFFF0000u;

static std::vector<std::uint32_t> masonry_document(const N& root) {
    const Doc doc = screen("t:ui/m", root);
    Context context;
    Raster host(doc, context, W, H);
    host.render(1.0f);
    return host.pixels();
}

static std::vector<std::uint32_t> masonry_button(const char* surface, bool hover) {
    N b = node("b", "Button").style("position", "absolute").style("left", 30).style("top", 20)
              .style("width", 100).style("height", 40);
    if (surface != nullptr) b.style("-sb-surface", surface);
    const Doc doc = screen("t:ui/btn", box("root").style("width", "100%").style("height", "100%").kids(b));
    Context context;
    Raster host(doc, context, W, H);
    host.render(1.0f);
    if (hover) {
        host.ui.pointer_move(80.0f, 40.0f);
        host.render(1.0f);
    }
    return host.pixels();
}

static std::vector<std::uint32_t> masonry_titled(const char* effect) {
    N lbl = label("t", "PAUSED").style("position", "absolute").style("left", 0).style("right", 0)
                .style("top", 10).style("font-size", 42).style("text-align", "center").style("color", "#FFDC64");
    if (effect != nullptr) lbl.style("-sb-text-effect", effect);
    return masonry_document(box("root").style("width", "100%").style("height", "100%")
                                .style("-sb-pixel-grid", "none").kids(lbl));
}

CASE(the_properties_are_known_checked_and_gated_by_ui_masonry) {
    for (const char* p : {"-sb-surface", "-sb-text-effect", "-sb-pixel-grid", "-sb-font-grid"}) {
        CHECK_EQ("ui-masonry", mua("style_feature", arr(p, "none")), p);
        CHECK(is_null(mua("style_problem", arr(p, "none"))), p);
    }
    CHECK_NULL(mua("style_problem", arr("-sb-surface", "panel")));
    // theme names (#384): the format checks the spelling, the host's theme the existence
    CHECK_NULL(mua("style_problem", arr("-sb-surface", "glass")));
    CHECK_NULL(mua("style_problem", arr("-sb-surface", "game:glass")));
    CHECK_NOT_NULL(mua("style_problem", arr("-sb-surface", "Glass")));
    CHECK_NOT_NULL(mua("style_problem", arr("-sb-symbol", "two words")));
    CHECK_NOT_NULL(mua("style_problem", arr("-sb-surface", 3)));
    CHECK_NOT_NULL(mua("style_problem", arr("-sb-text-effect", "glow")));
    CHECK_NOT_NULL(mua("style_problem", arr("-sb-pixel-grid", 0)));
}

CASE(no_pixel_grid_keeps_half_pixel_centres) {
    for (const char* grid : {"none", "device"}) {
        const Doc doc = screen("t:ui/grid", box("root").style("width", "100%").style("height", "100%")
                                   .style("align-items", "center").style("justify-content", "center")
                                   .style("-sb-pixel-grid", grid).kids(box("panel").style("width", 50).style("height", 50)));
        Context context;
        Raster host(doc, context, W, H);
        host.render(1.0f);
        const Rect r = host.ui.find("panel").rect();
        if (std::string(grid) == "none") {
            CHECK_NEAR(55.5f, r.x, 1e-4, "(161 - 50) / 2, unsnapped");
            CHECK_NEAR(35.5f, r.y, 1e-4);
            CHECK_EQ(0, number(host.ui.call("pixel_grid")));
        } else {
            CHECK_EQ(0, std::fmod(r.x, 1.0f), "device grid snaps to whole pixels");
            CHECK_EQ(1, number(host.ui.call("pixel_grid")));
        }
    }
}

CASE(off_the_grid_line_boxes_are_exact_and_font_grid_none_sizes_text_exactly) {
    // #299: 15 px text at 0.75. Legacy renderers place baselines directly, so off the pixel grid
    // the line box is the font's real height; -sb-font-grid: none drops the house half-pixel font
    // grid too (screens that built new Font(tf, size * scale)).
    const std::vector<std::pair<std::string, std::string>> cases{
        {"none", "none"}, {"none", "half"}, {"device", "half"}};
    for (const auto& c : cases) {
        const Doc doc = screen("t:ui/text", box("root").style("width", "100%").style("height", "100%")
                                   .style("-sb-pixel-grid", c.first).style("-sb-font-grid", c.second)
                                   .kids(label("row", "Cows").style("position", "absolute").style("top", 3.75)
                                             .style("font-size", 15)));
        Context context;
        Raster host(doc, context, W, H);
        host.render(0.75f);
        const Element row = host.ui.find("row");
        const float size = c.second == "none" ? 11.25f : 11.5f;
        const float expected = c.first == "none" ? size : static_cast<float>(std::ceil(size));
        const std::string id = c.first + "/" + c.second;
        CHECK_NEAR(expected, row.rect().height, 1e-4, id + " line box");
    }
}

CASE(device_lengths_are_valid_on_box_geometry_only_and_need_ui_masonry) {
    CHECK_NULL(mua("style_problem", arr("height", "1dpx")));
    CHECK_NULL(mua("style_problem", arr("border-radius", "3dpx")));
    CHECK_NULL(mua("style_problem", arr("margin-left", "-4.5dpx")));
    CHECK(is_null(mua("style_problem", arr("font-size", "12dpx"))), "unscaled legacy text");
    CHECK(is_null(mua("style_problem", arr("translate-x", "2dpx"))), "device-pixel motion (the menu shake)");
    CHECK_NOT_NULL(mua("style_problem", arr("transform-origin-x", "2dpx")));
    CHECK_NOT_NULL(mua("style_problem", arr("opacity", "1dpx")));
    CHECK_NULL(mua("style_problem", arr("-sb-sampling", "nearest-raw")));
    CHECK_EQ("ui-masonry", mua("style_feature", arr("-sb-sampling", "nearest-raw")));
    CHECK_NULL(mua("style_feature", arr("-sb-sampling", "nearest")));
    CHECK_NOT_NULL(mua("style_problem", arr("height", "dpx")));
    CHECK_EQ("ui-masonry", mua("style_feature", arr("height", "1dpx")));
    CHECK_NULL(mua("style_feature", arr("height", 1)));
}

CASE(device_lengths_ignore_the_ui_scale) {
    // #299: legacy screens draw 1 px separators and 4 px shadow offsets at every UI scale.
    const Doc doc = screen("t:ui/dpx", box("root").style("width", "100%").style("height", "100%")
                               .style("-sb-pixel-grid", "none").kids(
                                   box("rule").style("position", "absolute").style("left", "10dpx").style("top", 20)
                                       .style("width", 40).style("height", "1dpx"),
                                   box("frame").style("position", "absolute").style("left", 0).style("top", 0)
                                       .style("width", 30).style("height", 30).style("padding-left", "3dpx")
                                       .kids(box("inner").style("height", 5))));
    Context context;
    Raster host(doc, context, W, H);
    host.render(2.0f);
    const Rect rule = host.ui.find("rule").rect();
    CHECK_NEAR(10, rule.x, 1e-4, "left: 10dpx");
    CHECK_NEAR(40, rule.y, 1e-4, "top: 20 x 2");
    CHECK_NEAR(80, rule.width, 1e-4);
    CHECK_NEAR(1, rule.height, 1e-4, "height: 1dpx at scale 2");
    CHECK_NEAR(3, host.ui.find("inner").rect().x, 1e-4, "padding-left: 3dpx");
}

CASE(device_font_sizes_ignore_the_ui_scale) {
    const Doc doc = screen("t:ui/dpxfont", box("root").style("width", "100%").style("height", "100%")
                               .style("-sb-pixel-grid", "none").kids(
                                   label("fixed", "Loading").style("font-size", "24dpx"),
                                   label("scaled", "Loading").style("font-size", 24)));
    Context context;
    Raster host(doc, context, W, H);
    host.render(2.0f);
    CHECK_NEAR(24, host.ui.find("fixed").rect().height, 1e-4);
    CHECK_NEAR(48, host.ui.find("scaled").rect().height, 1e-4);
}

CASE(an_explicit_button_surface_ignores_hover_while_the_default_look_highlights) {
    CHECK(masonry_button(nullptr, false) != masonry_button(nullptr, true), "the default Button look hovers");
    CHECK(masonry_button("button", false) == masonry_button("button", true), "-sb-surface: button never hovers");
    CHECK(masonry_button("button-hover", false) == masonry_button(nullptr, true), "button-hover is the highlighted button");
}

CASE(text_effects_draw_the_title_stack_or_no_shadow) {
    const std::vector<std::uint32_t> title = masonry_titled("title");
    const std::vector<std::uint32_t> plain = masonry_titled("none");
    const std::vector<std::uint32_t> shadowed = masonry_titled(nullptr);
    CHECK(title != plain);
    CHECK(plain != shadowed);
}

CASE(labels_use_their_inherited_document_font_and_fall_back_to_the_house_font) {
    const Doc doc = screen("t:ui/fonts", box("root").style("width", "100%").style("height", "100%")
                               .style("flex-direction", "column").kids(
                                   box("mono").style("font", "t:fonts/mono").kids(
                                       label("narrow", "iiii").style("font-size", 14),
                                       label("wide", "WWWW").style("font-size", 14)),
                                   label("house", "iiii").style("font-size", 14),
                                   label("fallback", "iiii").style("font-size", 14).style("font", "t:fonts/missing")));
    Context context;
    context.with_font("t:fonts/mono", "fonts/JetBrainsMono-Regular.ttf");
    Raster host(doc, context, 200, 120);
    host.render(1.5f);
    const Element narrow = host.ui.find("narrow");
    const Element wide = host.ui.find("wide");
    CHECK_NEAR(narrow.rect().width, wide.rect().width, 0.5, "monospaced advances: the inherited font");
    const Element house = host.ui.find("house");
    const Element fallback = host.ui.find("fallback");
    // The rig has no FontMetrics; the house label's line box is the reference for the fallback.
    CHECK_NEAR(house.rect().height, fallback.rect().height, 0.51, "fallback");
}

static int count_findings(Ui& ui, const std::string& code) {
    int count = 0;
    const std::vector<Finding> all = ui.diagnostics();
    for (const Finding& finding : all) {
        if (finding.code == code) ++count;
    }
    return count;
}

CASE(a_surface_the_theme_lacks_paints_nothing_and_reports_once) {
    const Doc doc = screen("t:ui/theme", box("root").style("width", "100%").style("height", "100%")
                               .kids(box("pane").style("width", 40).style("height", 40)
                                         .style("-sb-surface", "glass").style("-sb-symbol", "dot").style("color", "#FF0000")));
    {
        Context context;
        Raster host(doc, context, 80, 60);
        host.render(1.0f);
        host.render(1.0f);
        CHECK_EQ(BACKDROP, host.color(20, 20));
        CHECK_EQ(1, count_findings(host.ui, "UNKNOWN_SURFACE"), "reported once, not per frame");
        CHECK_EQ(1, count_findings(host.ui, "UNKNOWN_SYMBOL"));
    }
    {
        Context context;
        context.with_drawer([](const Drawing& d) {
            if (d.kind == "surface" && d.name == "glass") {
                if (!d.prepare) d.fill(d.rect, RED);
                return true;
            }
            if (d.kind == "symbol" && d.name == "dot") {
                if (!d.prepare) d.fill(d.rect, d.color);
                return true;
            }
            return false;
        });
        Raster host(doc, context, 80, 60);
        host.render(1.0f);
        CHECK_EQ(RED, host.color(4, 4), "the game's theme paints the aliased surface");
        CHECK(!host.ui.has("UNKNOWN_SURFACE"));
        CHECK(!host.ui.has("UNKNOWN_SYMBOL"));
    }
}

CASE(a_game_widget_paints_itself_and_its_provider_under_its_legacy_alias) {
    Strings calls;
    Context context;
    context.with_drawer([&](const Drawing& d) {
        if (d.kind == "widget" && d.name == "game:Slot") {
            if (!d.prepare) {
                d.fill(d.rect, RED);
                d.draw_provider();
            }
            return true;
        }
        if (d.kind == "provider" && d.name == "rec") {
            calls.push_back((d.prepare ? "prepare:" : "draw:") + d.element.key());
            return true;
        }
        return false;
    });
    context.widgets = arr(obj("type", "game:Slot", "version", 1, "acceptsChildren", false, "measured", false,
                              "properties", arr(obj("name", "provider", "type", "string")), "role", "cell"));
    context.aliases = obj("ThemeTestSlot", "game:Slot");
    context.provider_widgets = list("game:Slot");
    const Doc doc = screen("t:ui/slot", box("root").style("width", "100%").style("height", "100%").kids(
        node("legacy", "ThemeTestSlot").prop("provider", "rec").style("width", 20).style("height", 20),
        node("named", "game:Slot").prop("provider", "rec").style("width", 20).style("height", 20)));
    Raster host(doc, context, 80, 60);
    CHECK(!host.ui.has("UNKNOWN_WIDGET"), "the alias resolves");
    host.layout(1.0f);
    host.prepare();
    host.paint();
    CHECK_EQ(list("prepare:legacy", "prepare:named", "draw:legacy", "draw:named"), calls);
    CHECK_EQ(RED, host.color(10, 10), "the widget's own look");
    CHECK_EQ("ThemeTestSlot", host.ui.root().children()[0].type(), "documents are never rewritten");
}

static constexpr std::uint32_t TL = 0xFFFF0000u;
static constexpr std::uint32_t TR = 0xFF00FF00u;
static constexpr std::uint32_t BL = 0xFFFFFF00u;
static constexpr std::uint32_t BR = 0xFFFF00FFu;
static constexpr std::uint32_t EDGE = 0xFF0000FFu;
static constexpr std::uint32_t CENTER = 0xFF808080u;

static std::uint32_t frame_pixel(int x, int y) {
    const bool left = x < 3;
    const bool right = x >= 9;
    const bool top = y < 3;
    const bool bottom = y >= 9;
    if (top && left) return TL;
    if (top && right) return TR;
    if (bottom && left) return BL;
    if (bottom && right) return BR;
    return left || right || top || bottom ? EDGE : CENTER;
}

static Object panel_sprite() {
    return obj("name", "panel", "x", 0, "y", 0, "w", 12, "h", 12,
               "slice", obj("left", 3, "top", 3, "right", 3, "bottom", 3));
}

static N panel_node(const std::string& ref, double w, double h) {
    return box("panel").style("background-image", ref).style("width", w).style("height", h);
}

static Doc sprite_screen(const std::string& ref, double w, double h) {
    return screen("t:ui/s", box("root").kids(panel_node(ref, w, h))).with_features(list("ui-sprites"));
}

CASE(nine_slice_panel_resizes_with_intact_corners) {
    Context context;
    context.with_image("t:ui/sheet#panel", 12, 12, frame_pixel, obj("normal", panel_sprite()));
    const std::vector<std::pair<int, int>> sizes{{40, 20}, {100, 64}, {13, 9}};
    for (float scale : {1.0f, 2.0f, 1.25f}) {
        for (const auto& size : sizes) {
            const Doc doc = sprite_screen("t:ui/sheet#panel", size.first, size.second);
            Raster host(doc, context, 320, 200);
            host.render(scale);
            const Rect r = host.ui.find("panel").rect();
            const int corner = std::max(1, static_cast<int>(std::round(scale))) * 3;  // snapped texels per corner
            const std::string at = std::to_string(size.first) + "x" + std::to_string(size.second) + " @" + show(scale);
            const int x0 = static_cast<int>(r.x);
            const int y0 = static_cast<int>(r.y);
            const int x1 = static_cast<int>(r.right()) - 1;
            const int y1 = static_cast<int>(r.bottom()) - 1;
            CHECK_EQ(TL, host.color(x0, y0), at);
            CHECK_EQ(TL, host.color(x0 + corner - 1, y0 + corner - 1), "whole corner " + at);
            CHECK_EQ(TR, host.color(x1, y0), at);
            CHECK_EQ(BL, host.color(x0, y1), at);
            CHECK_EQ(BR, host.color(x1, y1), at);
            if (r.width > static_cast<float>(2 * corner + 2) && r.height > static_cast<float>(2 * corner + 2)) {
                CHECK_EQ(EDGE, host.color(static_cast<int>(r.x + r.width / 2), y0), "top edge " + at);
                CHECK_EQ(EDGE, host.color(x0, static_cast<int>(r.y + r.height / 2)), "left edge " + at);
                CHECK_EQ(CENTER, host.color(static_cast<int>(r.x + r.width / 2), static_cast<int>(r.y + r.height / 2)),
                         "centre " + at);
                CHECK_EQ(EDGE, host.color(x0 + corner, y0), "the corner ends exactly " + at);
            }
            CHECK_EQ(BACKDROP, host.color(x1 + 1, y0), "nothing bleeds outside " + at);
        }
    }
}

CASE(below_the_minimum_slice_size_the_corners_shrink_without_corruption) {
    Context context;
    context.with_image("t:ui/sheet#panel", 12, 12, frame_pixel, obj("normal", panel_sprite()));
    const Doc doc = sprite_screen("t:ui/sheet#panel", 4, 4);
    Raster host(doc, context, 64, 64);
    host.render(1.0f);
    const Rect r = host.ui.find("panel").rect();
    CHECK_EQ(TL, host.color(static_cast<int>(r.x), static_cast<int>(r.y)));
    CHECK_EQ(BR, host.color(static_cast<int>(r.right()) - 1, static_cast<int>(r.bottom()) - 1));
    for (int y = static_cast<int>(r.y); y < static_cast<int>(std::ceil(r.bottom())); y++) {
        for (int x = static_cast<int>(r.x); x < static_cast<int>(std::ceil(r.right())); x++) {
            const std::uint32_t c = host.color(x, y);
            CHECK(c == TL || c == TR || c == BL || c == BR,
                  "only corner texels at (" + std::to_string(x) + "," + std::to_string(y) + ")");
        }
    }
}

CASE(skins_follow_the_control_state) {
    const Object idle = obj("name", "idle", "x", 0, "y", 0, "w", 3, "h", 3);
    const Object hot = obj("name", "hot", "x", 9, "y", 0, "w", 3, "h", 3);
    const Object off = obj("name", "off", "x", 0, "y", 9, "w", 3, "h", 3);
    Context context;
    context.with_image("t:ui/sheet#btn", 12, 12, frame_pixel, obj("normal", idle, "hover", hot, "disabled", off));
    const Doc doc = sprite_screen("t:ui/sheet#btn", 30, 30);
    Raster host(doc, context, 100, 100);
    host.render(1.0f);
    const Element el = host.ui.find("panel");
    const Rect r = el.rect();
    const int cx = static_cast<int>(r.x + 15);
    const int cy = static_cast<int>(r.y + 15);
    CHECK_EQ(TL, host.render(1.0f).color(cx, cy), "normal");
    host.ui.pointer_move(static_cast<float>(cx), static_cast<float>(cy));
    CHECK_EQ(TR, host.render(1.0f).color(cx, cy), "hover");
    host.ui.find("panel").set_enabled(false);
    CHECK_EQ(BL, host.render(1.0f).color(cx, cy), "disabled beats hover");
    host.ui.pointer_leave();
    host.ui.find("panel").set_enabled(true);
    host.ui.find("panel").set_state("active", true);
    CHECK_EQ(TL, host.render(1.0f).color(cx, cy), "no pressed region: falls back to normal");
}

CASE(animated_sprites_follow_the_ui_clock_and_repaint_only_on_frame_changes) {
    const Object blink = obj("name", "blink", "x", 0, "y", 0, "w", 3, "h", 3,
                             "frames", arr(obj("x", 0, "y", 0, "duration", 0.1),
                                           obj("x", 9, "y", 0, "duration", 0.2)),
                             "loop", "loop");
    Context context;
    context.with_image("t:ui/sheet#blink", 12, 12, frame_pixel, obj("normal", blink));
    const Doc doc = sprite_screen("t:ui/sheet#blink", 12, 12);
    Raster host(doc, context, 40, 40);
    host.render(1.0f);
    const Rect r = host.ui.find("panel").rect();
    CHECK_EQ(TL, host.color(static_cast<int>(r.x), static_cast<int>(r.y)));
    CHECK(host.ui.animating());
    host.ui.take_dirty_region();
    host.ui.frame(0.05);
    CHECK(host.ui.take_dirty_region().empty(), "no repaint inside a frame");
    host.ui.frame(0.06);
    const Rect dirty = host.ui.take_dirty_region();
    CHECK(!dirty.empty(), "the frame boundary dirties the sprite");
    CHECK(dirty.contains(r.x + 1, r.y + 1));
    CHECK_EQ(TR, host.render(1.0f).color(static_cast<int>(r.x), static_cast<int>(r.y)));
    host.ui.frame(0.2);
    CHECK_EQ(TL, host.render(1.0f).color(static_cast<int>(r.x), static_cast<int>(r.y)), "loops after 0.3 s");

    host.ui.preferences(true, 1.0f);
    host.ui.frame(0.1);
    CHECK_EQ(TL, host.render(1.0f).color(static_cast<int>(r.x), static_cast<int>(r.y)), "reduced motion holds the still");
    CHECK(!host.ui.animating());
}

CASE(images_measure_as_the_sprites_logical_size) {
    const Object dot = obj("name", "dot", "x", 4, "y", 4, "w", 4, "h", 4, "logicalWidth", 8, "logicalHeight", 6);
    Context context;
    context.with_image("t:ui/sheet#dot", 12, 12, frame_pixel, obj("normal", dot));
    const Doc doc = screen("t:ui/s", box("root").style("flex-direction", "row").style("align-items", "flex-start")
                               .kids(panel_node("none", 1, 1), node("icon", "Image").prop("source", "t:ui/sheet#dot")))
                        .with_features(list("ui-sprites"));
    Raster host(doc, context, 100, 100);
    host.render(2.0f);
    const Rect r = host.ui.find("icon").rect();
    CHECK_NEAR(16, r.width, 1e-3);
    CHECK_NEAR(12, r.height, 1e-3);
}
