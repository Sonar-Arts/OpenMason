// Retained Yoga layout through the runtime: legacy fidelity, flex fixtures, scaling, hits, invalidation.
#include "ui_doc_rig.hpp"

using namespace doc_rig;

// --- Helpers ---------------------------------------------------------------------------------------------------------

static constexpr float EPS = 1e-3f;
static const std::string BUTTON = "t:ui/components/button";

static Ui laid_free(const Doc& doc, float w, float h) {
    return laid(doc, Context().without_pixel_grid(), w, h);
}

static void check_rect(const Element& e, float x, float y, float w, float h) {
    const Rect r = e.rect();
    const std::string msg = show(e) + " was " + show(r);
    CHECK_NEAR(x, r.x, 1e-3, msg);
    CHECK_NEAR(y, r.y, 1e-3, msg);
    CHECK_NEAR(w, r.width, 1e-3, msg);
    CHECK_NEAR(h, r.height, 1e-3, msg);
}

/** Today's pause menu as a document: a fixed panel centring stone buttons (a component). */
static Doc pause_document(bool online) {
    std::vector<N> buttons;
    for (const std::string& id : list("resume", "statistics", "glossary", "settings", "resync", "quit")) {
        N b = inst(id, BUTTON, obj());
        b.cls("menu-button");
        if (id == "resync" && !online) {
            b.style("display", "none");
        }
        buttons.push_back(b);
    }
    return screen("t:ui/pause", box("root").style("width", "100%").style("height", "100%")
            .style("justify-content", "center").style("align-items", "center")
            .kids(box("panel").style("width", 520).style("height", 560).style("justify-content", "center")
                .style("align-items", "center").style("row-gap", 20).style("padding-top", 50)
                .kids(buttons)),
        sheet("pause", rule(".menu-button", "-sb-tint", "#FFFFFF")));
}

static Context pause_context(float grid) {
    const Doc button = component(BUTTON, node("surface", "Button").cls("stone-button"), contract({}),
        sheet("button", rule(".stone-button", "width", 360, "height", 50)));
    Context context;
    context.pixel_grid = grid;
    context.with_component(button);
    return context;
}

static bool reported(Ui& ui, const std::string& code, const std::string& key) {
    return ui.has(code, key);
}

// --- Legacy fidelity -------------------------------------------------------------------------------------------------

CASE(pause_menu_reproduces_legacy_geometry_through_documents_and_components) {
    const Value fixture = json(resource("ui/fixtures/legacy-geometry.json"));
    const Value cases = get(fixture, "cases");
    int compared = 0;
    for (const Value& c : *cases.array()) {
        if (text(get(c, "screen")) != "pause") {
            continue;
        }
        const Value framebuffer = get(c, "framebuffer");
        const int fb_w = static_cast<int>(number(item(framebuffer, 0)));
        const int fb_h = static_cast<int>(number(item(framebuffer, 1)));
        const float scale = static_cast<float>(number(get(c, "uiScale")));
        const bool online = get(c, "online").is_true();
        for (float grid : {0.0f, 1.0f}) {
            Ui ui = laid(pause_document(online), pause_context(grid), static_cast<float>(fb_w), static_cast<float>(fb_h), scale);
            const Value rects = get(c, "rects");
            for (const auto& [key, rect] : *rects.object()) {
                const Rect r = ui.find(key).rect();
                float want[4];
                bool integral = true;
                for (std::size_t i = 0; i < 4; ++i) {
                    want[i] = static_cast<float>(number(item(rect, i)));
                    integral &= want[i] == std::rint(static_cast<double>(want[i]));
                }
                // Grid off reproduces today's float math exactly; the device grid may
                // round fractional legacy edges by at most one pixel.
                const float tol = (grid == 0 || integral) ? EPS : 1.0f + EPS;
                const std::string msg = show(fb_w) + "x" + show(fb_h) + " x" + show(scale)
                    + (online ? " online " : " ") + key + " grid " + show(grid) + " was " + show(r);
                CHECK_NEAR(want[0], r.x, tol, msg);
                CHECK_NEAR(want[1], r.y, tol, msg);
                CHECK_NEAR(want[2], r.width, tol, msg);
                CHECK_NEAR(want[3], r.height, tol, msg);
                ++compared;
            }
            if (!online) {
                CHECK(ui.find("resync").is_collapsed());
            }
        }
    }
    CHECK(compared >= 70, "compared " + show(compared));
}

// --- Flexbox fixtures ------------------------------------------------------------------------------------------------

CASE(wrap_places_overflow_on_the_next_line) {
    const Doc doc = screen("t:ui/wrap", box("root").kids(box("row").style("width", 100)
        .style("flex-direction", "row").style("flex-wrap", "wrap").kids(
            box("a").style("width", 40).style("height", 10),
            box("b").style("width", 40).style("height", 10),
            box("c").style("width", 40).style("height", 10))));
    Ui ui = laid_free(doc, 800, 600);
    check_rect(ui.find("a"), 0, 0, 40, 10);
    check_rect(ui.find("b"), 40, 0, 40, 10);
    check_rect(ui.find("c"), 0, 10, 40, 10);
}

CASE(grow_and_shrink_share_free_space) {
    const Doc doc = screen("t:ui/grow", box("root").kids(
        box("grow").style("width", 300).style("height", 10).style("flex-direction", "row").kids(
            box("g1").style("flex-basis", 100).style("flex-grow", 1),
            box("g2").style("flex-basis", 100).style("flex-grow", 2)),
        box("shrink").style("width", 150).style("height", 10).style("flex-direction", "row").kids(
            box("s1").style("width", 100).style("flex-shrink", 1),
            box("s2").style("width", 100).style("flex-shrink", 1))));
    Ui ui = laid_free(doc, 800, 600);
    CHECK_NEAR(100 + 100 / 3.0f, ui.find("g1").rect().width, EPS);
    CHECK_NEAR(100 + 200 / 3.0f, ui.find("g2").rect().width, EPS);
    CHECK_NEAR(75, ui.find("s1").rect().width, EPS);
    CHECK_NEAR(75, ui.find("s2").rect().width, EPS);
}

CASE(justify_and_align_place_children) {
    const Doc doc = screen("t:ui/justify", box("root").kids(box("row").style("width", 100).style("height", 50)
        .style("flex-direction", "row").style("justify-content", "space-between").style("align-items", "center")
        .kids(box("a").style("width", 10).style("height", 10),
            box("b").style("width", 10).style("height", 10),
            box("c").style("width", 10).style("height", 20).style("align-self", "flex-end"))));
    Ui ui = laid_free(doc, 800, 600);
    check_rect(ui.find("a"), 0, 20, 10, 10);
    check_rect(ui.find("b"), 45, 20, 10, 10);
    check_rect(ui.find("c"), 90, 30, 10, 20);
}

CASE(absolute_anchors_pin_to_corners_and_centres) {
    const Doc doc = screen("t:ui/abs", box("root").style("width", 200).style("height", 100)
        .style("padding-left", 10).style("padding-top", 10).kids(
            box("flow").style("height", 5),
            box("br").style("position", "absolute").style("right", 5).style("bottom", 5)
                .style("width", 20).style("height", 20),
            box("mid").style("position", "absolute").style("left", "50%").style("top", "50%")
                .style("width", 20).style("height", 20).style("margin-left", -10).style("margin-top", -10),
            box("tl").style("position", "absolute").style("left", 0).style("top", 0)
                .style("width", 8).style("height", 8)));
    Ui ui = laid_free(doc, 800, 600);
    check_rect(ui.find("flow"), 10, 10, 190, 5);
    check_rect(ui.find("br"), 175, 75, 20, 20);
    check_rect(ui.find("mid"), 90, 40, 20, 20);
    check_rect(ui.find("tl"), 0, 0, 8, 8);
}

CASE(percent_and_auto_margins_resolve) {
    const Doc doc = screen("t:ui/pct", box("root").style("width", 300).style("height", 100).kids(
        box("half").style("width", "50%").style("height", 10),
        box("centred").style("width", 60).style("height", 10).style("margin-left", "auto").style("margin-right", "auto")));
    Ui ui = laid_free(doc, 800, 600);
    check_rect(ui.find("half"), 0, 0, 150, 10);
    check_rect(ui.find("centred"), 120, 10, 60, 10);
}

CASE(measured_labels_size_from_the_host_and_scale) {
    const Doc doc = screen("t:ui/text", box("root").style("align-items", "flex-start")
        .kids(label("hello", "Hello"), label("long", "Hello world")));
    Context ctx = fixed_text();
    {
        Ui ui = laid(doc, ctx, 800, 600, 1);
        check_rect(ui.find("hello"), 0, 0, 40, 16);
        check_rect(ui.find("long"), 0, 16, 88, 16);
    }
    {
        Ui ui = laid(doc, ctx, 800, 600, 1.5f);
        check_rect(ui.find("hello"), 0, 0, 60, 24);
    }
}

// --- Scale, DPI and viewport -----------------------------------------------------------------------------------------

CASE(ui_scale_and_pixel_ratio_scale_geometry_independently) {
    Context ctx = pause_context(0);
    Ui base = laid(pause_document(true), ctx, 800, 600, 1, 1);
    Ui scaled = laid(pause_document(true), ctx, 1600, 1200, 2, 1);
    Ui hi_dpi = laid(pause_document(true), ctx, 1600, 1200, 1, 2);
    for (const Element& e : base.elements()) {
        const Rect r = e.rect();
        for (Ui* other : {&scaled, &hi_dpi}) {
            const Rect o = other->find(e.key()).rect();
            CHECK_NEAR(r.x * 2, o.x, EPS, e.key());
            CHECK_NEAR(r.y * 2, o.y, EPS, e.key());
            CHECK_NEAR(r.width * 2, o.width, EPS, e.key());
        }
    }
}

CASE(narrow_and_wide_windows_keep_the_panel_centred) {
    Context ctx = pause_context(1);
    Ui ui = laid(pause_document(false), ctx, 640, 1080, 1);
    check_rect(ui.find("panel"), 60, 260, 520, 560);
    ui.metrics(3440, 1440, 1);
    const Stats stats = ui.update();
    CHECK_EQ(0, stats.records, "a viewport change re-lays out without re-pushing styles");
    CHECK(stats.laid_out);
    check_rect(ui.find("panel"), 1460, 440, 520, 560);
}

// --- Hits and visibility ---------------------------------------------------------------------------------------------

// Render-vs-hit agreement is checked against painted pixels in paint/RenderHitAgreementTest
// (fractional scales, translation, rotation, scale) and paint/UiPaintTest.

CASE(hidden_collapsed_ignored_and_disabled_behave_differently) {
    const Doc doc = screen("t:ui/vis", box("root").style("width", 300).style("height", 300).kids(
        box("hidden").style("height", 50).style("visibility", "hidden"),
        box("after").style("height", 50),
        box("gone").style("height", 50).style("display", "none"),
        box("under").style("height", 50),
        box("overlay").style("position", "absolute").style("left", 0).style("top", 100)
            .style("width", 300).style("height", 50).style("picking-mode", "ignore"),
        node("btn", "Button").style("height", 50)));
    Ui ui = laid_free(doc, 800, 600);
    check_rect(ui.find("after"), 0, 50, 300, 50);
    CHECK_EQ(ui.root(), ui.hit_test(10, 25), "hidden keeps its space but is not hit");
    check_rect(ui.find("under"), 0, 100, 300, 50);
    CHECK_EQ(ui.find("under"), ui.hit_test(10, 125), "collapsed takes no space; ignore lets hits through");
    CHECK(ui.find("gone").is_collapsed());
    ui.find("btn").set_enabled(false);
    ui.update();
    CHECK_EQ(ui.find("btn"), ui.hit_test(10, 175), "disabled is still hit; input routing decides");
    CHECK(!ui.find("btn").is_enabled_in_hierarchy());
}

CASE(overflow_hidden_clips_hits) {
    const Doc doc = screen("t:ui/clip", box("root").kids(
        box("clip").style("width", 50).style("height", 50).style("overflow", "hidden").kids(
            box("big").style("width", 200).style("height", 200).style("flex-shrink", 0))));
    Ui ui = laid_free(doc, 800, 600);
    CHECK_EQ(ui.find("big"), ui.hit_test(25, 25));
    CHECK_EQ(ui.root(), ui.hit_test(100, 100), "outside the clip the child is not hit");
}

// --- Invalidation ----------------------------------------------------------------------------------------------------

CASE(conditional_collapse_reflows_siblings) {
    Context ctx = pause_context(0);
    Ui ui = laid(pause_document(true), ctx, 1920, 1080, 1);
    check_rect(ui.find("resume"), 780, 365, 360, 50);
    ui.find("resync").set_style("display", "none");
    const Stats stats = ui.update();
    CHECK_EQ(1, stats.records, "only the collapsed element re-pushes its record");
    check_rect(ui.find("resume"), 780, 400, 360, 50);
    check_rect(ui.find("quit"), 780, 680, 360, 50);
    ui.find("resync").clear_style("display");
    ui.update();
    check_rect(ui.find("resume"), 780, 365, 360, 50);
}

CASE(unchanged_frames_do_no_work_and_paint_only_changes_skip_layout) {
    Context ctx = pause_context(0);
    Ui ui = laid(pause_document(true), ctx, 1920, 1080, 1);
    ui.take_dirty_region();
    const Stats idle = ui.update();
    CHECK_EQ(0, idle.styles);
    CHECK(!idle.laid_out);
    CHECK(ui.take_dirty_region().empty());

    const Element surface = ui.find("statistics/surface");
    surface.set_style("-sb-tint", "#FF0000");
    const Stats paint = ui.update();
    CHECK_EQ(1, paint.styles);
    CHECK_EQ(0, paint.records);
    CHECK(!paint.laid_out, "a paint-only change never reaches Yoga");
    CHECK_EQ(surface.rect(), ui.take_dirty_region(), "only the restyled element needs repainting");
}

CASE(content_changes_remeasure_only_the_affected_region) {
    const Doc doc = screen("t:ui/content", box("root").style("align-items", "flex-start").kids(
        box("top").style("width", 100).style("height", 100),
        box("row").style("flex-direction", "row").kids(label("name", "Bob"), label("tail", "!"))));
    Context ctx = fixed_text();
    Ui ui = laid(doc, ctx, 800, 600, 1);
    ui.take_dirty_region();
    ui.find("name").set_prop("text", "Robert");
    const Stats stats = ui.update();
    CHECK_EQ(1, stats.remeasured);
    CHECK_EQ(0, stats.records);
    check_rect(ui.find("name"), 0, 100, 48, 16);
    check_rect(ui.find("tail"), 48, 100, 8, 16);
    const Rect dirty = ui.take_dirty_region();
    CHECK_NEAR(100, dirty.y, EPS, "the untouched block above is not invalidated: " + show(dirty));
    CHECK(dirty.bottom() <= 116 + EPS, show(dirty));
    check_rect(ui.find("top"), 0, 0, 100, 100);
}

CASE(new_text_in_a_box_sized_by_its_style_only_repaints) {
    // The F3 overlay's values: a label with a fixed width and height cannot move when its text
    // changes, so Yoga is not run for it; an auto-sized or baseline-aligned label still is.
    const Doc doc = screen("t:ui/fixed-text", box("root").style("align-items", "flex-start").kids(
        box("row").style("flex-direction", "row").kids(
            label("fixed", "12 ms").style("width", 60).style("height", 16),
            label("free", "3")),
        box("based").style("flex-direction", "row").style("align-items", "baseline").kids(
            label("aligned", "x").style("width", 60).style("height", 16))));
    Context ctx = fixed_text();
    Ui ui = laid(doc, ctx, 800, 600, 1);
    ui.take_dirty_region();
    const Rect before = ui.find("fixed").rect();
    ui.find("fixed").set_prop("text", "1234.56 ms");
    const Stats fixed_stats = ui.update();
    CHECK_EQ(0, fixed_stats.remeasured);
    CHECK(!fixed_stats.laid_out, "a fixed box never reaches Yoga for new text");
    CHECK_EQ(before, ui.find("fixed").rect());
    CHECK_EQ(before, ui.take_dirty_region(), "it is still repainted");

    ui.find("free").set_prop("text", "345");
    const Stats free_stats = ui.update();
    CHECK_EQ(1, free_stats.remeasured, "an auto-sized label is re-measured");
    CHECK_NEAR(24, ui.find("free").rect().width, EPS, "3 glyphs of the fixed 8 px test measurer");

    ui.find("aligned").set_prop("text", "yyy");
    CHECK_EQ(1, ui.update().remeasured, "a baseline-aligned box is re-measured");
}

CASE(a_pushed_record_rechecks_its_own_subtree) {
    // the row stops shrink-wrapping: the cyclic finding below it goes, though only the row was pushed
    const Doc doc = screen("t:ui/recheck", box("root").kids(
        box("row").style("flex-direction", "row").style("align-self", "flex-start")
            .kids(box("pct").style("width", "50%").style("height", 10)),
        box("other").style("height", 10)));
    Ui ui = laid_free(doc, 800, 600);
    CHECK(ui.has("CYCLIC_PERCENTAGE", "pct"));
    ui.find("row").set_style("width", 400);
    const Stats stats = ui.update();
    CHECK_EQ(1, stats.records);
    CHECK(!ui.has("CYCLIC_PERCENTAGE"), show(ui.diagnostics()));
}

// --- Diagnostics and lifecycle ---------------------------------------------------------------------------------------

CASE(cyclic_percentages_and_conflicting_constraints_are_reported) {
    const Doc doc = screen("t:ui/cycle", box("root").kids(
        // A shrink-wrapped row: its width depends on the child that asks for half of it.
        box("row").style("flex-direction", "row").style("align-self", "flex-start")
            .kids(box("pct").style("width", "50%").style("height", 10)),
        box("fine").style("width", "50%"),
        box("conflict").style("min-width", 100).style("max-width", 50),
        box("over").style("position", "absolute").style("left", 0).style("right", 0).style("width", 10)));
    Ui ui = laid_free(doc, 800, 600);
    CHECK(ui.has("CYCLIC_PERCENTAGE", "pct"), show(ui.diagnostics()));
    CHECK(!ui.has("CYCLIC_PERCENTAGE", "fine"), "a stretched child of the viewport is definite");
    int conflicts = 0;
    for (const Finding& d : ui.diagnostics()) {
        if (d.code == "CONFLICTING_CONSTRAINTS") {
            ++conflicts;
        }
    }
    CHECK(conflicts >= 2);
    CHECK(ui.has("CONFLICTING_CONSTRAINTS"));
}

CASE(close_releases_the_native_tree) {
    Ui ui = laid_free(screen("t:ui/close", box("root")), 10, 10);
    CHECK(!ui.is_closed());
    ui.close();
    CHECK(ui.is_closed());
    ui.close();
    CHECK_NULL(ui.hit_test(1000, 1000));
}

CASE(the_same_duplicate_key_is_refused_every_time_not_just_the_first) {
    Ui ui(screen("t:ui/dup", box("root").kids(box("a"))), Context());
    const Element original = ui.find("a");
    for (int attempt = 0; attempt < 3; ++attempt) {
        CHECK_THROWS(std::invalid_argument, ui.root().insert_child(-1, box("a")));
        CHECK_EQ(original, ui.find("a"), "the original keeps its key (attempt " + show(attempt) + ")");
        CHECK_EQ(1, ui.root().children().size());
    }
}

CASE(an_instance_closed_before_its_first_layout_never_builds_a_native_tree) {
    Ui ui(screen("t:ui/early", box("root")), Context());
    CHECK(!ui.is_closed());
    ui.close();
    CHECK(ui.is_closed(), "closed even though it never laid out");
    CHECK_EQ(false, ui.update().laid_out);
    CHECK(ui.is_closed());
    ui.close();  // idempotent
}

CASE(layout_findings_follow_the_current_styles_not_the_first_ones) {
    const Doc doc = screen("t:ui/findings", box("root").kids(
        box("row").style("flex-direction", "row").style("align-self", "flex-start")
            .kids(box("pct").style("width", "50%").style("height", 10)),
        box("conflict").style("min-width", 100).style("max-width", 50)));
    Ui ui = laid(doc, Context(), 800, 600);
    CHECK(reported(ui, "CYCLIC_PERCENTAGE", "pct"));
    CHECK(reported(ui, "CONFLICTING_CONSTRAINTS", "conflict"));

    ui.find("conflict").set_style("max-width", 200);
    ui.update();
    CHECK(!reported(ui, "CONFLICTING_CONSTRAINTS", "conflict"), "a fixed conflict stops being reported");

    // Only the PARENT changes: the child's own record is untouched, its percentage is now definite.
    ui.find("row").set_style("width", 400);
    ui.update();
    CHECK(!reported(ui, "CYCLIC_PERCENTAGE", "pct"), "re-checked through the parent's change");
    ui.find("row").clear_style("width");
    ui.update();
    CHECK(reported(ui, "CYCLIC_PERCENTAGE", "pct"));
}

CASE(sub_pixel_mode_lets_animated_translations_glide_while_static_ones_stay_snapped) {
    const Doc doc = screen("t:ui/slide", box("root").kids(
        box("slide").style("width", 10).style("height", 10).kids(box("child").style("width", 4).style("height", 4)),
        box("still").style("width", 10).style("height", 10).style("translate-x", 2.4)));
    Ui ui = laid(doc, Context(), 200, 100, 1);
    ui.find("slide").set_animated_style("translate-x", 3.3);
    ui.update();
    CHECK_NEAR(3, ui.find("slide").rect().x, 1e-6, "snapped by default");
    ui.set_subpixel_animation(true);
    ui.update();
    CHECK_NEAR(3.3, ui.find("slide").rect().x, 1e-4, "glides when enabled");
    CHECK_NEAR(3.3, ui.find("child").rect().x, 1e-4, "its subtree moves with it");
    CHECK_NEAR(2, ui.find("still").rect().x, 1e-6, "static translations stay on whole pixels");
    ui.find("slide").clear_animated_style("translate-x");
    ui.update();
    CHECK_NEAR(0, ui.find("slide").rect().x, 1e-6);
}
