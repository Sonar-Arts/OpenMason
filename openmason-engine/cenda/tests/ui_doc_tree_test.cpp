// Component expansion, structural edits, scrolling, overlays and live reload of running UI documents.
#include "ui_doc_rig.hpp"

#include <algorithm>

using namespace doc_rig;

// --- Component expansion -------------------------------------------------------------------------------------------

static const std::string CARD = "t:ui/components/card";

// A card: root Box(.card) > title Label bound to .title, plus a body slot.
static Doc card(const std::string& title_default, const Value& root_width) {
    return component(CARD,
        box("frame").name("frame").cls("card").style("width", root_width).kids(
            label("title", title_default).name("title").bind("prop:text", ".title"),
            box("body")),
        contract({param("title", "string", title_default), param("count", "int", 0)}, {slot("body", "body")}),
        sheet("card", rule(".card", "height", 40), rule(".card:hover", "opacity", 0.5)));
}

template <typename... Components>
static Context ctx(const Components&... components) {
    Context context;
    (context.with_component(components), ...);
    return context;
}

CASE(one_component_instantiates_twice_with_isolated_state_and_different_properties) {
    const Doc doc = screen("t:ui/two", box("root").kids(
        inst("a", CARD, obj("title", "Alpha")),
        inst("b", CARD, obj("title", "Beta"))));
    Ui ui = run(doc, ctx(card("Untitled", 100)));

    CHECK_EQ("Alpha", ui.find("a/title").text("text"));
    CHECK_EQ("Beta", ui.find("b/title").text("text"));
    CHECK_NOT_NULL(ui.find("a/frame"));

    ui.find("a/frame").set_state("hover", true);
    ui.find("a/title").set_prop("text", "ignored");  // bound: rejected
    ui.find("a/frame").add_class("picked");
    ui.resolve_styles();
    CHECK_EQ(0.5, ui.find("a/frame").number("opacity", 1));
    CHECK_EQ(1, ui.find("b/frame").number("opacity", 1), "hover stays on its instance");
    CHECK(ui.find("a/frame").has_class("picked"));
    CHECK(!ui.find("b/frame").has_class("picked"));
}

CASE(golden_pause_menu_expands_its_stone_buttons) {
    const Doc pause = pause_menu();
    Context context;
    context.with_component(stone_button());
    context.with_sheet(THEME_ID, sheet("stone"));
    Ui ui = run(pause, context);

    const auto diagnostics = ui.diagnostics();
    CHECK(std::ranges::none_of(diagnostics, [](const Finding& d) { return d.severity == "ERROR"; }), show(diagnostics));
    CHECK_EQ("Resume Game", ui.find("resume/label").text("text"));
    CHECK_EQ("Quit to Menu", ui.find("quit/label").text("text"));
    CHECK_EQ(360.0, ui.find("resume/button").style("width"), "component sheet applies");
    CHECK(ui.find("quit/button").has_class("danger"), "override addClasses");
    CHECK(!ui.find("resume/button").has_class("danger"));
    const Element icon = ui.find("quit_icon");
    CHECK(!is_null(icon), "slot content keeps its outer-document id as key");
    CHECK_EQ(ui.find("quit/icon_box"), icon.parent(), "slot content lands in the slot host");

    // The pause sheet's "Instance .danger:hover" reaches into the component.
    const Element quit = ui.find("quit/button");
    quit.set_state("hover", true);
    ui.resolve_styles();
    CHECK_EQ("#FF8080FF", quit.base_style("-sb-tint"));
    // The button's :hover rule declares a 0.1 s tint transition (#295): it eases in on the UI clock.
    CHECK_EQ("#FF808000", quit.style("-sb-tint"), "starts from no tint");
    ui.advance_clock(0.1);
    ui.resolve_styles();
    CHECK_EQ("#FF8080FF", quit.style("-sb-tint"));
    ui.find("resume/button").set_state("selected", true);  // declared custom state, but not .danger
    ui.resolve_styles();
    CHECK(is_null(ui.find("resume/button").style("-sb-tint")), ":selected alone needs .danger too");
}

CASE(parameter_and_slot_mistakes_are_diagnosed) {
    const Doc doc = screen("t:ui/bad", box("root").kids(
        inst("a", CARD, obj("title", 5, "colour", "red"), {}, {{"footer", {box("f")}}})));
    Ui ui = run(doc, ctx(card("Untitled", 100)));
    CHECK(ui.has("PARAM_TYPE"));
    CHECK(ui.has("UNKNOWN_PARAM"));
    CHECK(ui.has("UNKNOWN_SLOT"));
    CHECK_EQ("Untitled", ui.find("a/title").text("text"), "a mistyped param falls back to its default");
    CHECK(is_null(ui.find("f")), "content for an unknown slot is dropped");
}

CASE(missing_and_recursive_components_leave_an_empty_instance) {
    const std::string loop_a = "t:ui/components/loop_a";
    const std::string loop_b = "t:ui/components/loop_b";
    const Doc a = component(loop_a, box("ra").kids(inst("toB", loop_b, obj())), contract({}));
    const Doc b = component(loop_b, box("rb").kids(inst("toA", loop_a, obj())), contract({}));
    const Doc doc = screen("t:ui/loop", box("root").kids(inst("x", loop_a, obj()), inst("y", "t:ui/nope", obj())));
    Ui ui = run(doc, ctx(a, b));
    CHECK(ui.has("RECURSIVE_COMPONENT"));
    CHECK(ui.has("MISSING_COMPONENT"));
    // Keys join node ids through instances only: x > (loop_a) toB > (loop_b) toA.
    CHECK(!is_null(ui.find("x/toB/toA")), "expansion stops at the repeat");
    CHECK(ui.find("x/toB/toA").children().empty());
    CHECK(ui.find("y").children().empty());
}

CASE(nested_overrides_reach_through_instances_and_outer_authors_win) {
    const std::string outer = "t:ui/components/panel";
    const Doc panel = component(outer, box("p").kids(
        inst("inner", CARD, obj("title", "Inner"),
            {override_style("frame", obj("width", 70), list("from-panel"), list())}, {})),
        contract({}));
    const Doc doc = screen("t:ui/nest", box("root").kids(
        inst("x", outer, obj(), {
            override_style("inner/frame", obj("width", 80), list("from-screen"), list("card")),
            override_style("inner/ghost", obj("width", 1), list(), list())}, {})));
    Ui ui = run(doc, ctx(panel, card("Untitled", 100)));
    const Element frame = ui.find("x/inner/frame");
    CHECK_EQ(80.0, frame.style("width"), "the outermost override wins");
    CHECK(frame.has_class("from-panel") && frame.has_class("from-screen"));
    CHECK(!frame.has_class("card"), "removeClasses");
    const auto diagnostics = ui.diagnostics();
    CHECK(std::ranges::any_of(diagnostics, [](const Finding& d) {
        return d.code == "OVERRIDE_TARGET_MISSING" && d.element == "x" && d.message.find("inner/ghost") != std::string::npos;
    }), show(diagnostics));
}

CASE(component_source_edits_propagate_without_overwriting_overrides) {
    const Doc doc = screen("t:ui/edit", box("root").kids(
        inst("a", CARD, obj(), {
            override_style("frame", obj("width", 50), list(), list()),
            override_props("title", obj())}, {})));
    Ui v1 = run(doc, ctx(card("Version one", 100)));
    CHECK_EQ(50.0, v1.find("a/frame").style("width"));
    CHECK_EQ("Version one", v1.find("a/title").text("text"));

    // The component's author changes the default title and the root width, and adds a style.
    const Doc edited = component(CARD,
        box("frame").name("frame").cls("card").style("width", 200).style("min-height", 30).kids(
            label("title", "Version two").name("title").bind("prop:text", ".title"), box("body")),
        contract({param("title", "string", "Version two")}, {slot("body", "body")}));
    Ui v2 = run(doc, ctx(edited));
    CHECK_EQ(50.0, v2.find("a/frame").style("width"), "explicit override survives");
    CHECK_EQ(30.0, v2.find("a/frame").style("min-height"), "new source style arrives");
    CHECK_EQ("Version two", v2.find("a/title").text("text"), "new source default arrives");
}

CASE(rename_and_reparent_keep_stable_keys_and_overrides) {
    const Doc before = screen("t:ui/rr", box("root").kids(
        inst("go", CARD, obj("title", "Go"), {override_style("frame", obj("width", 33), list(), list())}, {}).name("goButton")));
    const Doc after = screen("t:ui/rr", box("root").kids(box("group").kids(
        inst("go", CARD, obj("title", "Go"), {override_style("frame", obj("width", 33), list(), list())}, {}).name("startButton"))));
    Ui a = run(before, ctx(card("x", 100)));
    Ui b = run(after, ctx(card("x", 100)));
    Ui* instances[] = {&a, &b};
    for (Ui* ui : instances) {
        CHECK_EQ("Go", ui->find("go/title").text("text"));
        CHECK_EQ(33.0, ui->find("go/frame").style("width"));
    }
    CHECK_EQ(a.find("go"), a.q("#goButton"));
    CHECK_EQ(b.find("go"), b.q("#startButton"), "the name is a handle, the key is the identity");
    CHECK_EQ("group", b.find("go").parent().key());
}

CASE(document_sheets_outrank_component_sheets_which_stay_scoped) {
    const Sheet doc_sheet = sheet("doc", rule(".card", "height", 99));
    const Doc doc = screen("t:ui/scope", box("root").kids(
        inst("a", CARD, obj()),
        box("lookalike").cls("card")), sheet("noop"), doc_sheet);
    Ui ui = run(doc, ctx(card("x", 100)));
    CHECK_EQ(99.0, ui.find("a/frame").style("height"), "outer document restyles internals");
    ui.find("lookalike").set_state("hover", true);
    ui.resolve_styles();
    CHECK_EQ(1, ui.find("lookalike").number("opacity", 1),
        "the component's :hover rule does not leak outside its instance");
}

CASE(widget_descriptors_validate_nodes) {
    N too_new = node("future", "Label");
    too_new.version(9);
    const Doc doc = screen("t:ui/w", box("root").kids(
        node("odd", "Gizmo"),
        label("l", "x").prop("txet", "typo"),
        node("bad", "Label").prop("text", 5),
        label("parent", "x").kids(box("orphan")),
        too_new));
    Ui ui = run(doc, Context());
    CHECK(ui.has("UNKNOWN_WIDGET"));
    CHECK(ui.has("UNKNOWN_PROPERTY"));
    CHECK(ui.has("PROPERTY_TYPE"));
    CHECK(ui.has("CHILDREN_NOT_ALLOWED"));
    CHECK(ui.has("UNSUPPORTED_WIDGET_VERSION"));
    CHECK_EQ("", ui.find("bad").text("text"), "a mistyped prop is dropped, not coerced");
    CHECK_NULL(ui.find("orphan"));
    CHECK(!is_null(ui.find("odd")), "unknown widgets keep a placeholder so the screen still lays out");
}

// --- Scrolling -----------------------------------------------------------------------------------------------------

static constexpr float EPS = 1e-3f;
static const std::string TILE = "t:ui/components/tile";

static Doc list_screen(int rows) {
    N view = node("list", "ScrollView").style("width", 100).style("height", 60).style("padding-bottom", 5);
    for (int i = 0; i < rows; i++) {
        view.kids(box("row" + std::to_string(i)).style("height", 20));
    }
    return screen("t:ui/list", box("root").kids(view));
}

CASE(scroll_views_clamp_move_their_content_and_never_relayout) {
    Ui ui = laid(list_screen(5), Context(), 400, 300);
    const Element list_element = ui.find("list");
    CHECK(list_element.is_scroll_container());
    CHECK_NEAR(5 * 20 + 5 - 60, list_element.max_scroll_y(), EPS, "content + padding beyond the view");
    CHECK_NEAR(0, list_element.max_scroll_x(), EPS, "a vertical ScrollView never scrolls sideways");
    CHECK_NEAR(60, ui.find("row3").rect().y, EPS);

    ui.take_dirty_region();
    list_element.scroll_to(0, 1000);
    const Stats stats = ui.update();
    CHECK(!stats.laid_out, "scrolling is a visual change, not a layout");
    CHECK_NEAR(45, list_element.scroll_y(), EPS, "clamped to the content");
    CHECK_NEAR(60 - 45, ui.find("row3").rect().y, EPS);
    CHECK_NEAR(60, ui.find("row3").layout_rect().y, EPS, "layout geometry is untouched");
    const Rect dirty = ui.take_dirty_region();
    CHECK(dirty.y >= -EPS && dirty.bottom() <= 105 + EPS, "only the view's content area: " + show(dirty));

    CHECK_EQ(ui.find("row2"), ui.hit_test(50, 1), "row2 (layout y 40) now sits at the top");
    CHECK(is_null(ui.hit_test(50, -30)), "row0 scrolled above the view is clipped, not hit");
    CHECK_EQ(ui.find("row3"), ui.hit_test(50, 20));
    CHECK(!(ui.find("row4") == ui.hit_test(50, 70)), "content below the view is clipped");
}

CASE(scroll_into_view_reveals_an_element_and_content_changes_reclamp) {
    Ui ui = laid(list_screen(6), Context(), 400, 300);
    const Element list_element = ui.find("list");
    ui.find("row5").scroll_into_view();
    CHECK_NEAR(6 * 20 - 60, list_element.scroll_y(), EPS, "the last row's bottom meets the view's bottom");
    ui.find("row0").scroll_into_view();
    CHECK_NEAR(0, list_element.scroll_y(), EPS);
    list_element.scroll_by(0, 1000);
    ui.find("row5").remove();
    ui.find("row4").remove();
    ui.update();
    CHECK_NEAR(4 * 20 + 5 - 60, list_element.scroll_y(), EPS, "a shorter list pulls the offset back in range");
}

CASE(scroll_views_need_the_scroll_feature_declared) {
    const Doc undeclared = list_screen(2);
    const Strings problems = validate(undeclared);
    CHECK(std::ranges::any_of(problems, [](const std::string& d) {
        return d.find("UNDECLARED_FEATURE") != std::string::npos;
    }), show(problems));
    const Doc declared = undeclared.with_features(list("ui-scroll"));
    const Strings declared_problems = validate(declared);
    CHECK(std::ranges::none_of(declared_problems, [](const std::string& d) { return d.starts_with("ERROR"); }));
}

// --- Overlays ------------------------------------------------------------------------------------------------------

CASE(overlay_layers_paint_above_and_escape_clips) {
    const Doc doc = screen("t:ui/overlay", box("root").kids(
        box("clip").style("width", 50).style("height", 50).style("overflow", "hidden").kids(
            box("tooltip").style("position", "absolute").style("left", 30).style("top", 30)
                .style("width", 80).style("height", 40).style("-sb-layer", 5)),
        box("later").style("width", 200).style("height", 100)));
    Ui ui = laid(doc, Context(), 400, 300);
    CHECK_EQ(ui.find("tooltip"), ui.hit_test(60, 60),
        "an overlay sits above the later sibling and is not cut off by its ancestor's clip");
    ui.find("tooltip").set_style("-sb-layer", 0);
    ui.update();
    CHECK_EQ(ui.find("later"), ui.hit_test(60, 60), "back in the clip, under the later sibling");
}

// --- Structural edits -----------------------------------------------------------------------------------------------

static Doc tile() {
    return component(TILE, box("frame").cls("tile").kids(label("caption", "?").bind("prop:text", ".caption")),
        contract({param("caption", "string", "?")}, {}),
        sheet("tile", rule(".tile", "width", 30, "height", 30)));
}

static Context with_tile() { return Context().with_component(tile()); }

CASE(elements_can_be_inserted_and_removed_while_the_instance_runs) {
    const Doc doc = screen("t:ui/grid", box("root").kids(box("grid").style("flex-direction", "row")),
        sheet("s", rule(".new", "height", 12)));
    Ui ui = laid(doc, with_tile(), 400, 300);
    const Element grid = ui.find("grid");
    const Element a = grid.insert_child(-1, inst("t1", TILE, obj("caption", "One")));
    const Element b = grid.insert_child(0, box("first").cls("new").style("width", 10));
    ui.update();
    CHECK_EQ(list("first", "t1"), keys(grid.children()));
    CHECK_EQ("One", ui.find("t1/caption").text("text"), "inserted instances expand their component");
    CHECK_NEAR(12, b.rect().height, EPS, "document sheets match inserted elements");
    CHECK_NEAR(10, a.rect().x, EPS, "layout includes the new children");
    CHECK_NEAR(30, ui.find("t1/frame").rect().width, EPS, "the component's sheet arrived with it");

    CHECK_THROWS(std::invalid_argument, grid.insert_child(-1, box("first")));
    CHECK_THROWS(std::invalid_argument, ui.find("t1/caption").insert_child(0, box("x")), "labels are leaves");

    a.remove();
    ui.update();
    CHECK_NULL(ui.find("t1"));
    CHECK(is_null(ui.find("t1/caption")), "the whole subtree leaves the key index");
    CHECK(a.is_removed());
    CHECK_THROWS(std::logic_error, a.remove());
    CHECK_THROWS(std::invalid_argument, ui.root().remove());
    CHECK_EQ(1, grid.children().size());
    grid.insert_child(-1, inst("t1", TILE, obj("caption", "Again")));
    ui.update();
    CHECK_EQ("Again", ui.find("t1/caption").text("text"), "a freed key can be reused");
}

// --- Live reload ---------------------------------------------------------------------------------------------------

CASE(reload_picks_up_component_edits_and_keeps_instance_state) {
    const Doc doc = screen("t:ui/reload", box("root").kids(
        inst("t1", TILE, obj("caption", "Keep"), {override_style("frame", obj("width", 44), list(), list())}, {}),
        box("gone")));
    Ui ui = laid(doc, with_tile(), 400, 300);
    const Element frame = ui.find("t1/frame");
    frame.set_state("hover", true);
    frame.add_class("picked");
    frame.set_style("opacity", 0.5);

    // The component's author edits its sheet and adds a node; the screen drops "gone".
    const Doc new_tile = component(TILE, box("frame").cls("tile").kids(
        label("caption", "?").bind("prop:text", ".caption"), box("badge")),
        contract({param("caption", "string", "?")}, {}),
        sheet("tile", rule(".tile", "width", 30, "height", 60)));
    ui.context().with_component(new_tile);
    const Doc edited = screen("t:ui/reload", box("root").kids(
        inst("t1", TILE, obj("caption", "Keep"), {override_style("frame", obj("width", 44), list(), list())}, {})));
    const ReloadReport report = ui.reload(edited);
    ui.update();

    const Element next = ui.find("t1/frame");
    CHECK(!(frame == next), "elements are rebuilt");
    CHECK(frame.is_removed());
    CHECK(next.has_state("hover") && next.has_class("picked"), "instance state carried over");
    CHECK_EQ(0.5, next.number("opacity", 1));
    CHECK_NEAR(44, next.rect().width, EPS, "the explicit override still wins");
    CHECK_NEAR(60, next.rect().height, EPS, "the component's new sheet applies");
    CHECK_NOT_NULL(ui.find("t1/badge"));
    CHECK(std::find(report.added.begin(), report.added.end(), "t1/badge") != report.added.end());
    CHECK(std::find(report.dropped.begin(), report.dropped.end(), "gone") != report.dropped.end());
    CHECK(std::find(report.kept.begin(), report.kept.end(), "t1/frame") != report.kept.end());
}
