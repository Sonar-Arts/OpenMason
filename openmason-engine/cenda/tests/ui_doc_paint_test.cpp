// Painted pixels over real layouts: hit regions, text metrics, state visuals, layers and draw providers.
#include "ui_doc_rig.hpp"
#include "mason/paint.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <iterator>
#include <limits>
#include <string>

using namespace doc_rig;

static constexpr std::uint32_t BACKDROP = 0xFF000000u;
static constexpr std::uint32_t RED = 0xFFC02020u;
static constexpr std::uint32_t WHITE = 0xFFFFFFFFu;
static constexpr std::uint32_t TEXT_PRIMARY = 0xFFF7F7F2u;  // MStyle.TEXT_PRIMARY

static std::string hex(std::uint32_t value, bool padded = false) {
    char out[16];
    std::snprintf(out, sizeof out, padded ? "%08X" : "%x", static_cast<unsigned>(value));
    return out;
}

// StyleValues.color for the #RRGGBB values used by these documents; an unset value keeps its fallback, zero.
static std::uint32_t rgb(const Value& value) {
    const std::string digits = text(value);
    if (digits.empty()) return 0;
    return 0xFF000000u | static_cast<std::uint32_t>(std::stoul(digits.substr(1, 6), nullptr, 16));
}

static std::uint32_t background(const Element& e) { return rgb(e.style("background-color")); }

// The house font as the runtime sizes it: on the half-pixel grid. Its metrics are not in mason/paint.h: tests that need them look at what is painted.
struct HouseFont {
    explicit HouseFont(const Element& e, float scale) {
        const std::string bytes = resource("fonts/Minecraft.ttf");
        face = mp_typeface_from_data(reinterpret_cast<const std::uint8_t*>(bytes.data()), std::ssize(bytes));
        // 20 is MStyle.FONT_BUTTON.
        font = mp_font_create(face, std::round(static_cast<float>(e.number("font-size", 20)) * scale * 2) / 2);
    }
    ~HouseFont() { mp_object_destroy(font), mp_object_destroy(face); }
    HouseFont(const HouseFont&) = delete;
    float width(const std::string& s) const { return mp_font_measure(font, s.c_str(), static_cast<std::int32_t>(s.size())); }
    mp_object *face = nullptr, *font = nullptr;
};

// The painter over real layouts: render regions = hit regions, text metrics, state visuals.
// --- UiPaintTest: regions, layout and state visuals ----------------------------------------------------------------------

/**
 * Every element opaque and pickable: overlapping flow, an overlay layer, a scrolled and
 * clipped scroll view, a translated box and an overflow-hidden clip.
 */
static Doc regions() {
    return screen("t:ui/regions", box("root").style("background-color", "#101010").style("padding-left", 7)
            .style("padding-top", 5).style("flex-direction", "row").style("flex-wrap", "wrap").style("column-gap", 6)
            .style("row-gap", 4).kids(
                box("a").style("width", 40).style("height", 30).style("background-color", "#C02020"),
                box("b").style("width", 55).style("height", 22).style("background-color", "#20C020")
                    .style("translate-x", 9).style("translate-y", 3),
                node("scroller", "ScrollView").style("width", 60).style("height", 50)
                    .style("background-color", "#2020C0").kids(
                        box("row1").style("height", 30).style("background-color", "#C0C020"),
                        box("row2").style("height", 30).style("background-color", "#20C0C0"),
                        box("row3").style("height", 30).style("background-color", "#C020C0")),
                box("clip").style("width", 30).style("height", 30).style("overflow", "hidden")
                    .style("background-color", "#806040").kids(
                        box("spill").style("width", 80).style("height", 12).style("flex-shrink", 0)
                            .style("background-color", "#408060")),
                box("pop").style("position", "absolute").style("left", 30).style("top", 20).style("width", 50)
                    .style("height", 25).style("-sb-layer", 10).style("background-color", "#F0F0F0"),
                box("late").style("width", 70).style("height", 26).style("background-color", "#604080")));
}

CASE(every_painted_pixel_belongs_to_the_element_a_hit_returns_at_every_scale) {
    for (const float scale : {1.0f, 1.5f, 2.0f}) {
        Raster host(regions(), Context(), 260, 160);
        host.ui.find("scroller").scroll_to(0, 0);  // laid out on first render
        host.render(scale);
        const Element scroller = host.ui.find("scroller");
        scroller.scroll_to(0, 25 * scale);
        host.render(scale);
        CHECK_NEAR(25 * scale, scroller.scroll_y(), 1e-3, "scroll offset clamped inside the content");
        const Rect bar = scroller.rect();
        const float bar_left = bar.right() - 4 * scale;
        int compared = 0, wrong = 0;
        std::string first;
        for (int y = 0; y < host.height; y++) {
            for (int x = 0; x < host.width; x++) {
                const float px = static_cast<float>(x) + 0.5f;
                const float py = static_cast<float>(y) + 0.5f;
                if (px >= bar_left && bar.contains(px, py)) continue;  // the scrollbar paints over its own view
                const Element hit = host.ui.hit_test(px, py);
                const std::uint32_t want = hit ? background(hit) : BACKDROP;
                const std::uint32_t got = host.color(x, y);
                if (got != want) {
                    ++wrong;
                    if (first.empty()) {
                        first = "scale " + show(scale) + " pixel " + std::to_string(x) + "," + std::to_string(y) + " painted "
                            + hex(got) + " but a hit there returns " + show(hit) + " (" + hex(want) + ")";
                    }
                    continue;
                }
                ++compared;
            }
        }
        CHECK_EQ(0, wrong, first);
        CHECK(compared > host.width * host.height * 9 / 10);
    }
}

// The label whose rect (grown by the shadow) is nearest a pixel, for attribution.
static Element owner(Raster& host, int x, int y) {
    Element best;
    double best_d = std::numeric_limits<double>::max();
    const auto px = static_cast<float>(x), py = static_cast<float>(y);
    for (const Element& e : host.ui.elements()) {
        if (e.type() != "Label") continue;
        const Rect r = e.rect();
        const double dx = std::max(0.0f, std::max(r.x - px, px - r.right()));
        const double dy = std::max(0.0f, std::max(r.y - py, py - r.bottom()));
        const double d = dx + dy;
        if (d < best_d) {
            best_d = d;
            best = e;
        }
    }
    return best;
}

CASE(labels_are_measured_and_placed_by_the_shared_font_metrics) {
    const Doc doc = screen("t:ui/labels", box("root").style("align-items", "flex-start").style("padding-left", 4)
        .kids(label("small", "Resume Game"),
            label("big", "Paused").style("font-size", 36).style("color", "#FFCC55"),
            box("row").style("flex-direction", "row").style("align-items", "baseline").kids(
                label("r1", "Ab").style("font-size", 14), label("r2", "Ab").style("font-size", 40))));
    for (const float scale : {1.0f, 1.5f}) {
        Raster host(doc, Context(), 360, 220);
        host.render(scale);
        for (const std::string& key : list("small", "big", "r1", "r2")) {
            const Element el = host.ui.find(key);
            HouseFont font(el, scale);
            const Rect r = el.rect();
            // The layout takes a text outward to whole pixels, at both ends; not every platform's letters have whole widths.
            const float advance = font.width(el.text("text"));
            CHECK(r.width > advance - 0.01f && r.width < advance + 2, key + " is " + show(r.width) + " wide for an advance of " + show(advance));
            int inside = 0, outside = 0;
            const float shadow = 2.0f;  // house-style text shadow offset
            for (int y = 0; y < host.height; y++) {
                for (int x = 0; x < host.width; x++) {
                    if (host.color(x, y) == BACKDROP) continue;
                    const float px = static_cast<float>(x) + 0.5f;
                    const float py = static_cast<float>(y) + 0.5f;
                    const bool in = px >= r.x - 1 && px <= r.right() + shadow + 1
                        && py >= r.y - 1 && py <= r.bottom() + shadow + 1;
                    if (in) {
                        ++inside;
                    } else if (owner(host, x, y) == el) {
                        ++outside;
                    }
                }
            }
            CHECK(inside > 0, key + " painted no glyphs");
            CHECK_EQ(0, outside, key + " painted outside its rect");
        }
        // "Ab" stands on its baseline: the last row of its (light) glyphs. The shadow is dark.
        const auto bottom = [&](const char* key) {
            const Rect r = host.ui.find(key).rect();
            int last = -1;
            for (int y = 0; y < host.height; y++)
                for (int x = static_cast<int>(r.x); x < static_cast<int>(r.right()); x++)
                    if (static_cast<float>(y) >= r.y && (host.color(x, y) & 0xFF) > 0x80) last = y;
            return last;
        };
        CHECK(bottom("r1") > 0);
        CHECK_NEAR(bottom("r2"), bottom("r1"), 1.01, "align-items: baseline lines the text up");
    }
}

static Doc state_document() {
    return screen("t:ui/states", box("root").style("padding-left", 10).style("padding-top", 10).style("row-gap", 10)
            .kids(node("go", "Button").name("go").style("width", 120).style("height", 40).kids(
                    label("go_text", "Go").style("text-align", "center").style("flex-grow", 1)),
                node("stop", "Button").name("stop").style("width", 120).style("height", 40)),
            sheet("s", rule("Button:focus", "border-color", "#FFCC55", "border-left-width", 3,
                    "border-top-width", 3, "border-right-width", 3, "border-bottom-width", 3),
                rule("Label:disabled", "color", "#787878")));
}

CASE(pseudo_state_rules_change_what_is_painted_and_both_hosts_agree) {
    Raster game(state_document(), Context(), 200, 120);
    Raster preview(state_document(), Context(), 200, 120);
    game.render(1.0f);
    preview.render(1.0f);
    const Rect go = game.ui.find("go").rect();
    const int cx = static_cast<int>(go.x + 8);
    const int cy = static_cast<int>(go.y + go.height / 2);
    const std::uint32_t idle = game.color(cx, cy);

    for (Raster* h : {&game, &preview}) {
        h->ui.pointer_move(go.x + 10, go.y + 10);
        h->render(1.0f);
    }
    const std::uint32_t hovered = game.color(cx, cy);
    CHECK(idle != hovered, ":hover repaints the stone surface");
    CHECK(game.pixels() == preview.pixels(), "same document, same events, same pixels");

    for (Raster* h : {&game, &preview}) {
        h->ui.pointer_leave();
        h->ui.focus(h->ui.find("stop"), "PROGRAM");
        h->ui.find("go").set_enabled(false);
        h->render(1.0f);
    }
    const Rect stop = game.ui.find("stop").rect();
    CHECK_EQ(0xFFFFCC55u, game.color(static_cast<int>(stop.x) + 1, static_cast<int>(stop.y + stop.height / 2)), ":focus border");
    const std::uint32_t disabled = game.color(cx, cy);
    CHECK(idle != disabled, ":disabled repaints the button");
    CHECK(hovered != disabled);
    CHECK(game.pixels() == preview.pixels(), "focus and disabled agree too");
}

CASE(click_requires_press_and_release_on_the_same_enabled_element) {
    Raster host(state_document(), Context(), 200, 120);
    host.render(1.0f);
    const Rect go = host.ui.find("go").rect();
    const Rect stop = host.ui.find("stop").rect();
    host.ui.pointer_down(go.x + 5, go.y + 5);
    CHECK(host.ui.find("go").has_state("active"));
    CHECK(host.ui.root().has_state("active"), ":active applies to ancestors");
    host.ui.pointer_up(go.x + 6, go.y + 6);
    const Element clicked = host.ui.last_click();
    CHECK_EQ("go_text", clicked.key(), "the deepest element under the pointer is the target");
    CHECK_EQ("go", clicked.parent().key(), "its button is on the chain events bubble along (#288)");
    host.ui.pointer_down(go.x + 5, go.y + 5);
    host.ui.pointer_up(stop.x + 5, stop.y + 5);
    CHECK(!host.ui.last_click(), "release elsewhere is not a click");
    host.ui.find("go").set_enabled(false);
    host.ui.pointer_down(go.x + 5, go.y + 5);
    host.ui.pointer_up(go.x + 5, go.y + 5);
    CHECK(!host.ui.last_click(), "disabled elements are not clicked");
}

CASE(texture_backgrounds_tint_and_images_honour_scale_modes) {
    Context context;
    context.with_image("t:tex/checker", 4, 4, [](int x, int y) {
        return (x + y) % 2 == 0 ? 0xFFFFFFFFu : 0xFF000000u;
    });
    const Doc doc = screen("t:ui/tex", box("root").style("flex-direction", "row").kids(
        node("img", "Image").prop("source", "t:tex/checker"),
        box("stretch").style("width", 40).style("height", 40).style("background-image", "t:tex/checker"),
        box("tinted").style("width", 40).style("height", 40).style("background-image", "t:tex/checker")
            .style("-sb-tint", "#FF000080")));
    Raster r(doc, context, 160, 60);
    r.render(2.0f);
    const Rect img = r.ui.find("img").rect();
    CHECK_NEAR(4 * 2, img.width, 1e-3, "an Image measures as its texture size x scale");
    CHECK_EQ(0xFFFFFFFFu, r.color(static_cast<int>(img.x), static_cast<int>(img.y)), "nearest sampling keeps texels crisp");
    CHECK_EQ(0xFF000000u, r.color(static_cast<int>(img.x) + 2, static_cast<int>(img.y)));
    const Rect tinted = r.ui.find("tinted").rect();
    const std::uint32_t c = r.color(static_cast<int>(tinted.x) + 1, static_cast<int>(tinted.y) + 1);
    CHECK_EQ(0u, c & 0xFFu, "the tint removes blue from white texels");
}

CASE(label_colour_defaults_to_the_house_text_colour) {
    const Doc doc = screen("t:ui/colour", box("root").kids(label("l", "MMMM").style("font-size", 40)));
    Raster host(doc, Context(), 200, 80);
    host.render(1.0f);
    const Rect r = host.ui.find("l").rect();
    bool found = false;
    for (int y = static_cast<int>(r.y); y < static_cast<int>(std::ceil(r.bottom())) && !found; y++) {
        for (int x = static_cast<int>(r.x); x < static_cast<int>(std::ceil(r.right())); x++) {
            if (host.color(x, y) == TEXT_PRIMARY) {
                found = true;
                break;
            }
        }
    }
    CHECK(found, "solid glyph pixels use MStyle.TEXT_PRIMARY");
}

// Render and hit regions agree against PAINTED pixels (replaces a check that compared each
// element's rect with itself): at fractional UI scales, with translation, rotation and scale
// about origins, every pixel whose 3x3 neighbourhood hits one element shows that element's
// colour. Edge pixels (anti-aliased) are skipped; everything else must match.
// --- RenderHitAgreementTest: transformed geometry against painted pixels ---------------------------------------------------------

static Doc transformed() {
    return screen("t:ui/hits", box("root").style("background-color", "#101010").style("flex-direction", "row")
        .style("flex-wrap", "wrap").style("padding-left", 6).style("padding-top", 6).style("column-gap", 9)
        .style("row-gap", 9).kids(
            box("plain").style("width", 40).style("height", 30).style("background-color", "#C02020"),
            box("moved").style("width", 33).style("height", 21).style("background-color", "#20C020")
                .style("translate-x", 5.5).style("translate-y", 2.25),
            box("turned").style("width", 36).style("height", 24).style("background-color", "#2020C0")
                .style("rotate", 30),
            box("grown").style("width", 20).style("height", 20).style("background-color", "#C0C020")
                .style("scale", 1.4).style("transform-origin-x", 0).style("transform-origin-y", 0),
            box("parent").style("width", 50).style("height", 40).style("background-color", "#20C0C0")
                .style("rotate", -15).kids(
                    box("kid").style("width", 20).style("height", 12).style("background-color", "#C020C0")
                        .style("translate-x", 8).style("translate-y", 6))));
}

// True when all 8 neighbours hit the same element (the pixel is not on an anti-aliased edge).
static bool uniform(Raster& host, int x, int y, const Element& hit) {
    for (int dy = -1; dy <= 1; dy++) {
        for (int dx = -1; dx <= 1; dx++) {
            if (!(host.ui.hit_test(static_cast<float>(x + dx) + 0.5f, static_cast<float>(y + dy) + 0.5f) == hit)) return false;
        }
    }
    return true;
}

static bool close_colors(std::uint32_t a, std::uint32_t b) {
    for (int shift = 0; shift < 32; shift += 8) {
        const int av = static_cast<int>((a >> shift) & 0xFFu);
        const int bv = static_cast<int>((b >> shift) & 0xFFu);
        const int difference = av > bv ? av - bv : bv - av;
        if (difference > 2) return false;
    }
    return true;
}

CASE(every_interior_pixel_shows_the_element_a_hit_returns_at_fractional_scales) {
    for (const float scale : {0.75f, 1.0f, 1.25f, 1.5f}) {
        Raster host(transformed(), Context(), 300, 160);
        host.render(scale);
        int compared = 0, wrong = 0;
        std::string first;
        for (int y = 1; y < host.height - 1; y++) {
            for (int x = 1; x < host.width - 1; x++) {
                const Element hit = host.ui.hit_test(static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f);
                if (!hit || !uniform(host, x, y, hit)) continue;
                const std::uint32_t expected = background(hit);
                const std::uint32_t actual = host.color(x, y);
                if (!close_colors(expected, actual)) {
                    ++wrong;
                    if (first.empty()) {
                        first = "scale " + show(scale) + " pixel " + std::to_string(x) + "," + std::to_string(y) + " hits " + hit.key()
                            + " (#" + hex(expected, true) + ") but shows #" + hex(actual, true);
                    }
                    continue;
                }
                ++compared;
            }
        }
        CHECK_EQ(0, wrong, first);
        CHECK(compared > host.width * host.height / 2, "compared " + std::to_string(compared));
    }
}

// Paint layers and host providers after the #282 hardening: wrapped labels (C3), click-through
// and the pointer-anchored cursor layer (C2), overlay opacity, and the providers' GL phase (C1).
// --- UiPaintLayersTest: layers, providers and feature gates ---------------------------------------------------------------------

CASE(text_with_an_emoji_is_as_wide_as_it_paints) {
    const std::string emoji = "Gold \U0001F600 found";
    const Doc doc = screen("t:ui/emoji", box("root").style("align-items", "flex-start").kids(
        label("plain", "Gold  found"), label("emoji", emoji)));
    Raster host(doc, Context(), 300, 80);
    host.render(1.0f);
    const Element el = host.ui.find("emoji");
    HouseFont font(el, 1.0f);
    CHECK(el.rect().width >= host.ui.find("plain").rect().width, "it used to measure 0");
    CHECK_NEAR(font.width(emoji), el.rect().width, 0.51);
}

CASE(a_wrapped_label_grows_taller_when_narrow_and_paints_inside_its_rect) {
    const std::string words = "The furnace needs fuel before it can smelt anything at all";
    const Doc doc = screen("t:ui/wrap", box("root").style("align-items", "flex-start").kids(
        label("one", words),
        label("wrap", words).style("white-space", "normal").style("width", 140)));
    Raster host(doc, Context(), 480, 260);
    host.render(1.0f);
    const Element one = host.ui.find("one");
    const Element wrap = host.ui.find("wrap");
    Raster single(screen("t:ui/line", box("root").kids(label("a", "A"))), Context(), 100, 60);
    single.render(1.0f);
    const float line = single.ui.find("a").rect().height;
    const float lines = std::round(wrap.rect().height / line);
    CHECK(lines >= 3, "140 px wraps the sentence onto several lines, got " + show(lines));
    CHECK_NEAR(line, one.rect().height, 0.51, "nowrap stays one line (legacy)");
    CHECK_NEAR(line * lines, wrap.rect().height, 0.51, "height = lines x line height");
    CHECK_NEAR(140, wrap.rect().width, 0.51);
    const Rect r = wrap.rect();
    int inside = 0, wrong = 0;
    std::string first;
    for (int y = 0; y < host.height; y++) {
        for (int x = 0; x < host.width; x++) {
            const float px = static_cast<float>(x) + 0.5f;
            const float py = static_cast<float>(y) + 0.5f;
            if (host.color(x, y) == BACKDROP || py < r.y - 1) continue;
            if (py > one.rect().bottom() + 3 && px > r.right() + 3) {
                ++wrong;
                if (first.empty()) first = "wrapped text painted outside its box at " + std::to_string(x) + "," + std::to_string(y);
                continue;
            }
            ++inside;
        }
    }
    CHECK_EQ(0, wrong, first);
    CHECK(inside > 0);
}

CASE(pointer_events_none_is_click_through_and_inherited_until_auto_again) {
    const Doc doc = screen("t:ui/through", box("root").kids(
        box("under").style("position", "absolute").style("left", 0).style("top", 0).style("width", 100)
            .style("height", 100).style("background-color", "#C02020"),
        box("over").style("position", "absolute").style("left", 0).style("top", 0).style("width", 100)
            .style("height", 100).style("pointer-events", "none").kids(
                box("ghostChild").style("width", 40).style("height", 40),
                box("solidChild").style("width", 40).style("height", 40).style("pointer-events", "auto"))));
    Raster host(doc, Context(), 120, 120);
    host.render(1.0f);
    CHECK_EQ(host.ui.find("under"), host.ui.hit_test(80, 80), "the overlay passes hits through");
    CHECK_EQ(host.ui.find("under"), host.ui.hit_test(10, 10), "pointer-events is inherited");
    CHECK_EQ(host.ui.find("solidChild"), host.ui.hit_test(10, 50), "auto opts back in");
}

CASE(the_cursor_layer_follows_the_pointer_paints_on_top_and_is_never_hit) {
    const Doc doc = screen("t:ui/cursor", box("root").kids(
        box("panel").style("width", 120).style("height", 120).style("background-color", "#20C020"),
        box("popup").style("position", "absolute").style("left", 0).style("top", 0).style("width", 120)
            .style("height", 120).style("-sb-layer", 50).style("background-color", "#C02020").kids(
                box("carried").style("position", "absolute").style("-sb-anchor", "pointer").style("left", 4)
                    .style("top", 6).style("width", 10).style("height", 10)
                    .style("background-color", "#FFFFFF"))));
    Raster host(doc, Context(), 120, 120);
    host.render(1.0f);
    CHECK_EQ(RED, host.color(58, 50), "no pointer yet: nothing in the cursor layer");
    host.ui.pointer_move(50, 40);
    host.render(1.0f);
    const Element carried = host.ui.find("carried");
    CHECK_NEAR(54, carried.rect().x, 1e-3);
    CHECK_NEAR(46, carried.rect().y, 1e-3);
    CHECK_EQ(WHITE, host.color(58, 50), "painted above the higher authored layer");
    CHECK(!(carried == host.ui.hit_test(58, 50)), "the cursor layer is never hit");
    host.ui.pointer_move(80, 90);
    host.render(1.0f);
    CHECK_EQ(WHITE, host.color(88, 100));
    CHECK_EQ(RED, host.color(58, 50), "the old spot is repainted");
    host.ui.pointer_leave();
    host.render(1.0f);
    CHECK_EQ(RED, host.color(88, 100), "hidden while the pointer is outside the frame");
}

CASE(a_lifted_overlay_fades_with_its_ancestors) {
    const Doc doc = screen("t:ui/fade", box("root").kids(
        box("panel").style("width", 100).style("height", 100).style("opacity", 0.5).kids(
            box("pop").style("position", "absolute").style("left", 10).style("top", 10).style("width", 30)
                .style("height", 30).style("-sb-layer", 5).style("background-color", "#FFFFFF"))));
    Raster host(doc, Context(), 100, 100);
    host.render(1.0f);
    const std::uint32_t c = host.color(20, 20);
    const int g = static_cast<int>((c >> 8) & 0xFFu);
    CHECK_NEAR(128, g, 3, "white overlay at half its ancestor's opacity over black: " + hex(c));
    host.ui.find("panel").set_style("opacity", 0);
    host.render(1.0f);
    CHECK_EQ(BACKDROP, host.color(20, 20), "a fully faded ancestor hides its overlay");
}

CASE(a_missing_provider_paints_a_placeholder_and_reports_once) {
    const Doc doc = screen("t:ui/missing", box("root").kids(
        node("slot", "DrawProvider").prop("provider", "stonebreak:item-icon").style("width", 40)
            .style("height", 40),
        node("empty", "DrawProvider").style("width", 40).style("height", 40)));
    Raster host(doc, Context(), 100, 100);
    host.render(1.0f).render(1.0f);
    CHECK(host.ui.has("MISSING_DRAW_PROVIDER"));
    int reports = 0;
    for (const Finding& d : host.ui.diagnostics()) {
        if (d.code == "MISSING_DRAW_PROVIDER") ++reports;
    }
    CHECK_EQ(1, reports, "an empty DrawProvider (no provider id) is not an error");
    const std::uint32_t c = host.color(20, 8);
    CHECK(((c >> 16) & 0xFFu) > 100 && (c & 0xFFu) > 100 && ((c >> 8) & 0xFFu) < 60,
          "magenta placeholder, got " + hex(c));
}

CASE(providers_prepare_outside_the_frame_only_for_elements_that_will_paint) {
    Strings calls;
    Context context;
    context.with_drawer([&](const Drawing& d) {
        if (d.kind != "provider" || d.name != "rec") return false;
        calls.push_back((d.prepare ? "prepare:" : "draw:") + d.element.key());
        return true;
    });
    const Doc doc = screen("t:ui/prepare", box("root").kids(
        node("shown", "DrawProvider").prop("provider", "rec").style("width", 20).style("height", 20),
        node("collapsed", "DrawProvider").prop("provider", "rec").style("width", 20).style("height", 20)
            .style("display", "none"),
        box("faded").style("opacity", 0).kids(
            node("inFaded", "DrawProvider").prop("provider", "rec").style("width", 20).style("height", 20)),
        box("clip").style("width", 20).style("height", 20).style("overflow", "hidden").kids(
            box("spacer").style("width", 20).style("height", 40).style("flex-shrink", 0),
            node("clipped", "DrawProvider").prop("provider", "rec").style("width", 20).style("height", 20)
                .style("flex-shrink", 0))));
    Raster host(doc, context, 100, 200);
    host.layout(1.0f);
    host.prepare();
    CHECK_EQ(list("prepare:shown"), calls, "collapsed, faded and clipped-away slots skip prepare");
    // Raster::paint opens and closes its own frame; unlike MasonryUI.beginFrame it returns no boolean.
    host.paint();
    CHECK_EQ(list("prepare:shown", "draw:shown"), calls, "a clipped-away provider is not drawn either");
}

CASE(text_and_cursor_properties_are_feature_gated) {
    const Doc doc = screen("t:ui/features", box("root").kids(
        label("w", "x").style("white-space", "normal"),
        label("r", "x").prop("rich", true),
        box("c").style("-sb-anchor", "pointer"),
        box("p").style("pointer-events", "none")));
    const Strings used = used_features(doc);
    CHECK(std::find(used.begin(), used.end(), "ui-text") != used.end(), show(used));
    CHECK(std::find(used.begin(), used.end(), "ui-cursor") != used.end(), show(used));
}

CASE(a_steady_frame_updates_nothing) {
    Raster host(screen("t:ui/steady", box("root").kids(label("l", "Paused"))), Context(), 100, 60);
    host.render(1);
    CHECK(!host.ui.call("needs_update").is_true(), "one update settles a frame");
    host.render(1);
    CHECK_EQ(arr(0, 0, 0, 0, false), host.ui.call("last_update"), "nothing changed after the first update, so nothing is looked at again");
    host.ui.pointer_move(5, 5);  // hover changes a pseudo-state: the frame resolves styles again
    host.render(1);
    CHECK(!host.ui.call("needs_update").is_true());
    CHECK(!item(host.ui.call("last_update"), 4).is_true(), "and lays nothing out");
}
