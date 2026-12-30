// The cascade in a running document: selectors, specificity, layers, variables, what a change restyles. Without layout.
#include "ui_doc_rig.hpp"

using namespace doc_rig;

// --- Which declaration wins ------------------------------------------------------------------------------------------------

CASE(one_class_rule_restyles_every_matching_element) {
    Ui ui = run(screen("t:ui/menu", box("root").kids(node("a", "Button").cls("menu-button"), node("b", "Button").cls("menu-button"), node("c", "Button")),
                       sheet("s", rule(".menu-button", "-sb-tint", "#FF0000"))));
    CHECK_EQ(list("a", "b"), keys(ui.select(".menu-button")));
    CHECK_EQ("#FF0000", ui.find("a").style("-sb-tint"));
    CHECK_EQ("#FF0000", ui.find("b").style("-sb-tint"));
    CHECK_NULL(ui.find("c").style("-sb-tint"));
}

CASE(sheet_rank_beats_specificity_and_specificity_beats_order) {
    const Sheet theme = sheet("theme", rule("#x", "color", "#111111"));
    const Sheet first = sheet("first", rule("Label.big", "color", "#222222"), rule(".big", "color", "#333333"));
    const Sheet second = sheet("second", rule("Label", "color", "#444444"));
    Ui ui = run(screen("t:ui/rank", box("root").kids(label("x", "hi").name("x").cls("big")), first, second), Context().with_theme(theme));
    // Theme #x has the highest specificity but the lowest rank; inside the document,
    // Label.big (0,1,1) beats .big (0,1,0) and the later sheet's weaker Label rule.
    CHECK_EQ("#222222", shown(ui, "x", "color"));
}

CASE(later_rule_wins_on_equal_specificity) {
    Ui ui = run(screen("t:ui/order", box("root").kids(label("x", "hi").cls("a", "b")), sheet("s", rule(".a", "color", "#AAAAAA"), rule(".b", "color", "#BBBBBB"))));
    CHECK_EQ("#BBBBBB", shown(ui, "x", "color"));
}

CASE(inline_local_and_animation_layers_stack_in_order) {
    Ui ui = run(screen("t:ui/layers", box("root").kids(label("x", "hi").name("x").style("color", "#000001")), sheet("s", rule("#x", "color", "#FFFFFF"))));
    CHECK_EQ("#000001", shown(ui, "x", "color"), "inline beats any sheet rule");
    const Element x = ui.find("x");
    x.set_style("color", "#000002");
    ui.resolve_styles();
    CHECK_EQ("#000002", shown(ui, "x", "color"), "local write beats inline");
    x.set_animated_style("color", "#000003");
    ui.resolve_styles();
    CHECK_EQ("#000003", shown(ui, "x", "color"), "animation channel applies last");
    x.clear_animated_style("color");
    ui.resolve_styles();
    CHECK_EQ("#000002", shown(ui, "x", "color"), "releasing the channel restores the value underneath");
}

CASE(pseudo_states_restyle_and_disabled_inherits) {
    Ui ui = run(screen("t:ui/states", box("root").kids(node("btn", "Button").cls("b").kids(label("txt", "Go"))),
                       sheet("s", rule(".b", "opacity", 1), rule(".b:hover", "opacity", 0.75), rule("Label:disabled", "color", "#777777"))));
    const Element btn = ui.find("btn");
    CHECK_EQ(1.0, btn.number("opacity", -1));
    btn.set_state("hover", true);
    ui.resolve_styles();
    CHECK_EQ(0.75, btn.number("opacity", -1));
    btn.set_state("hover", false);
    btn.set_enabled(false);
    ui.resolve_styles();
    CHECK_EQ(1.0, btn.number("opacity", -1));
    CHECK_EQ("#777777", shown(ui, "txt", "color"), "children of a disabled element match :disabled");
    CHECK(!ui.find("txt").is_enabled_in_hierarchy());
}

CASE(variables_resolve_from_sheets_and_inherited_custom_properties) {
    const Sheet s = sheet("s", obj("--accent", "#C8A050"), list(), rule("Label", "color", "var(--accent)"));
    Ui ui = run(screen("t:ui/vars", box("root").kids(label("plain", "a"), box("themed").style("--accent", "#00FF00").kids(label("inner", "b"))), s));
    CHECK_EQ("#C8A050", shown(ui, "plain", "color"));
    CHECK_EQ("#00FF00", shown(ui, "inner", "color"), "a closer custom property wins for the subtree");
    ui.find("themed").set_style("--accent", "#0000FF");
    ui.resolve_styles();
    CHECK_EQ("#0000FF", shown(ui, "inner", "color"), "changing a token restyles descendants");
    CHECK_EQ("#C8A050", shown(ui, "plain", "color"));
}

CASE(unresolved_and_cyclic_variables_are_reported_and_dropped) {
    const Sheet s = sheet("s", obj("--a", "var(--b)", "--b", "var(--a)"), list(), rule("#x", "color", "var(--missing)"), rule("#y", "color", "var(--a)"));
    Ui ui = run(screen("t:ui/badvars", box("root").kids(label("x", "a").name("x"), label("y", "b").name("y")), s));
    CHECK_NULL(shown(ui, "x", "color"));
    CHECK_NULL(shown(ui, "y", "color"));
    CHECK(ui.has("UNRESOLVED_VARIABLE"));
    CHECK(ui.has("VARIABLE_CYCLE"));
}

CASE(mistyped_values_through_variables_are_dropped) {
    const Sheet s = sheet("s", obj("--size", "#FFFFFF"), list(), rule("#x", "width", "var(--size)"));
    Ui ui = run(screen("t:ui/mistyped", box("root").kids(box("x").name("x")), s));
    CHECK_NULL(ui.find("x").style("width"));
    CHECK(ui.has("STYLE_VALUE"));
}

CASE(inherited_properties_flow_down_and_others_do_not) {
    Ui ui = run(screen("t:ui/inherit", box("root").style("color", "#123456").style("width", 100).kids(box("mid").kids(label("leaf", "x")))));
    CHECK_EQ("#123456", shown(ui, "leaf", "color"));
    CHECK_NULL(ui.find("leaf").style("width"));
}

CASE(transitions_travel_with_the_winning_rule) {
    Ui ui = run(screen("t:ui/tr", box("root").kids(node("b", "Button").cls("b")), sheet("s", rule(".b:hover", {tr("-sb-tint", 0.1)}, "-sb-tint", "#FFFFFF"))));
    const Element b = ui.find("b");
    CHECK_NULL(b.transition("-sb-tint"));
    b.set_state("hover", true);
    ui.resolve_styles();
    CHECK_NOT_NULL(b.transition("-sb-tint"));
    CHECK_EQ(0.1, get(b.transition("-sb-tint"), "duration"));
}

CASE(local_class_toggles_stay_on_the_instance) {
    const Doc doc = screen("t:ui/cls", box("root").kids(box("x").cls("base")), sheet("s", rule(".on", "opacity", 0.5)));
    Ui a = run(doc), b = run(doc);
    a.find("x").add_class("on");
    a.resolve_styles();
    b.resolve_styles();
    CHECK_EQ(0.5, a.find("x").number("opacity", 1));
    CHECK_EQ(1, b.find("x").number("opacity", 1), "another instance is untouched");
}

CASE(undeclared_custom_states_are_reported) {
    Ui ui = run(screen("t:ui/st", box("root").kids(box("x")), sheet("s", obj(), list("selected"), rule(".a:selected", "opacity", 0.5))));
    ui.find("x").set_state("selected", true);
    CHECK(!ui.has("UNKNOWN_STATE"));
    ui.find("x").set_state("pressed", true);
    CHECK(ui.has("UNKNOWN_STATE"));
}

CASE(writes_to_bound_targets_are_reported_and_ignored) {
    Ui ui = run(screen("t:ui/bound", box("root").kids(label("x", "a").bind("prop:text", "session.title"))));
    const Element x = ui.find("x");
    CHECK(!x.set_prop("text", "hacked"));
    CHECK_EQ("a", x.text("text"));
    CHECK(ui.has("BOUND_PROPERTY_WRITE"));
}

// --- What a change restyles: only what a selector can reach ----------------------------------------------------------------

// A 3x3 grid of slots, each a Button with a Label inside.
static Doc grid(const Sheet& s) {
    std::vector<N> slots;
    for (int i = 0; i < 9; i++) {
        const std::string id = "s" + std::to_string(i);
        slots.push_back(node(id, "Button").cls("slot").kids(label(id + "l", "x").cls("count")));
    }
    return screen("t:ui/grid", box("root").kids(slots), s);
}

CASE(a_state_only_subjects_test_restyles_the_element_alone) {
    Ui ui = run(grid(sheet("s", rule(".slot:hover", "background-color", "#FFFFFF"))));
    ui.find("s4").set_state("hover", true);
    CHECK_EQ(1, ui.resolve_styles(), "only the hovered slot re-cascades, not its label");
    CHECK_EQ("#FFFFFF", ui.find("s4").style("background-color"));
}

CASE(a_state_tested_in_an_ancestor_compound_restyles_the_subtree) {
    Ui ui = run(grid(sheet("s", rule(".slot:hover > .count", "color", "#FFFF00"))));
    ui.find("s4").set_state("hover", true);
    CHECK_EQ(2, ui.resolve_styles(), "the slot and its label");
    CHECK_EQ("#FFFF00", shown(ui, "s4l", "color"));
    ui.find("s4").set_state("hover", false);
    ui.resolve_styles();
    CHECK_NULL(shown(ui, "s4l", "color"));
}

CASE(a_state_no_selector_tests_restyles_nothing) {
    Ui ui = run(grid(sheet("s", rule(".slot", "width", 10))));
    ui.find("s4").set_state("hover", true);
    CHECK_EQ(0, ui.resolve_styles());
    ui.find("s4").add_class("unused");
    CHECK_EQ(0, ui.resolve_styles());
}

CASE(disabling_a_parent_restyles_descendants_that_match_disabled) {
    Ui ui = run(grid(sheet("s", rule(".count:disabled", "color", "#808080"))));
    ui.find("s4").set_enabled(false);
    ui.resolve_styles();
    CHECK_EQ("#808080", shown(ui, "s4l", "color"), ":disabled is inherited by the subtree");
}

CASE(an_animated_inherited_colour_flows_to_children_without_disturbing_their_own_values) {
    Ui ui = run(screen("t:ui/hud", box("root").kids(
        box("panel").style("color", "#FFFFFF").kids(label("plain", "a"), label("own", "b").style("color", "#00FF00"), box("inner").kids(label("deep", "c"))))));
    for (const char* c : {"#FF0000FF", "#800000FF", "#FF0000FF"}) {
        ui.find("panel").set_animated_style("color", c);
        ui.resolve_styles();
        CHECK_EQ(c, shown(ui, "plain", "color"));
        CHECK_EQ(c, shown(ui, "deep", "color"), "inherited through an element that declares nothing");
        CHECK_EQ("#00FF00", shown(ui, "own", "color"), "a declared value still wins over the inherited one");
    }
    ui.find("panel").clear_animated_style("color");
    ui.resolve_styles();
    CHECK_EQ("#FFFFFF", shown(ui, "deep", "color"));
}

CASE(a_custom_property_change_still_re_cascades_children) {
    Ui ui = run(screen("t:ui/vars", box("root").kids(box("panel").style("--accent", "#111111").kids(label("t", "a").style("color", "var(--accent)")))));
    CHECK_EQ("#111111", shown(ui, "t", "color"));
    ui.find("panel").set_style("--accent", "#222222");
    ui.resolve_styles();
    CHECK_EQ("#222222", shown(ui, "t", "color"));
}

CASE(indexed_resolution_keeps_the_cascade_order) {
    Ui ui = run(screen("t:ui/order", box("root").kids(node("x", "Button").cls("slot")),
                       sheet("s", rule(".slot", "color", "#000001"), rule("Button", "color", "#000002"), rule("Button.slot", "color", "#000003"), rule(".slot", "color", "#000004"))));
    CHECK_EQ("#000003", shown(ui, "x", "color"), "highest specificity wins regardless of bucket");
}
