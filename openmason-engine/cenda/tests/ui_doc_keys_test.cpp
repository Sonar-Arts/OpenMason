// Key consumption, repeat and controller rules, focus navigation, modal trapping and popup dismissal (#288).
#include "ui_doc_rig.hpp"

using namespace doc_rig;

static N button(const std::string& id) {
    return node(id, "Button").style("width", 60).style("height", 30);
}

static Doc menu() {
    return screen("t:ui/keys", box("root").style("width", 400).style("height", 300).kids(
        button("first"), button("second"), button("third")));
}

// A 3×2 grid: a b c / d e f.
static Doc grid() {
    return screen("t:ui/grid", box("root").style("width", 400).style("height", 300).kids(
        box("row1").style("flex-direction", "row").style("column-gap", 10).kids(button("a"), button("b"), button("c")),
        box("row2").style("flex-direction", "row").style("column-gap", 10).style("margin-top", 10)
            .kids(button("d"), button("e"), button("f"))));
}

// A menu with two buttons, and a dialog (hidden at first) over the right side.
static Doc menu_and_dialog() {
    return screen("t:ui/modal", box("root").style("width", 400).style("height", 300).kids(
        box("menu").kids(button("open"), button("other")),
        box("dialog").prop("focusScope", "modal").style("display", "none").style("position", "absolute")
            .style("left", 200).style("top", 50).style("width", 150).style("height", 150).kids(
                button("cancel"), button("ok").prop("autofocus", true))));
}

static void show(InputRig& r, const std::string& key) {
    r.el(key).set_style("display", "flex");
    r.frame();
}

static void hide(InputRig& r, const std::string& key) {
    r.el(key).set_style("display", "none");
    r.frame();
}

// A dropdown: a button and a popup list below it.
static Doc dropdown() {
    return screen("t:ui/popup", box("root").style("width", 400).style("height", 300).kids(
        button("opener"), button("elsewhere"),
        box("list").prop("focusScope", "popup").style("display", "none").style("position", "absolute")
            .style("left", 0).style("top", 100).style("width", 100).kids(button("item1"), button("item2"))));
}

CASE(keys_that_do_nothing_in_the_ui_fall_through) {
    InputRig r(screen("t:ui/empty", box("root").style("width", 100).style("height", 100)));
    CHECK(!r.press(87 /* W */), "W walks the player when no UI wants it");
    CHECK(!r.press(KEY_DOWN), "no focusable elements: arrows are gameplay's");
    CHECK(!r.press(KEY_ESCAPE), "Escape opens the pause menu, not ours");
}

CASE(a_release_or_repeat_is_consumed_exactly_when_its_press_was) {
    InputRig r(menu());
    CHECK(r.ui.key_down(KEY_DOWN, 0, false));
    CHECK(r.ui.key_down(KEY_DOWN, 0, true));
    CHECK(r.ui.key_up(KEY_DOWN, 0));
    CHECK(!r.ui.key_down(87, 0, false));
    CHECK(!r.ui.key_up(87, 0));
}

CASE(a_key_held_across_a_screen_switch_never_acts_in_the_new_screen) {
    Strings clicks;
    InputRig r(menu());
    r.el("root").on("CLICK", [&](Event& e) { clicks.push_back(e.target.key()); });
    r.ui.focus(r.el("first"), "KEYBOARD");
    // Enter went down in the previous screen: this router never saw the press.
    CHECK(!r.ui.key_down(KEY_ENTER, 0, true), "a stale repeat is not ours");
    CHECK(!r.ui.key_up(KEY_ENTER, 0), "nor its release");
    CHECK_EQ(list(), clicks);
}

CASE(navigation_repeats_but_confirm_does_not) {
    Strings clicks;
    InputRig r(menu());
    r.el("root").on("CLICK", [&](Event& e) { clicks.push_back(e.target.key()); });
    r.ui.key_down(KEY_DOWN, 0, false);
    r.ui.key_down(KEY_DOWN, 0, true);
    r.ui.key_down(KEY_DOWN, 0, true);
    r.ui.key_up(KEY_DOWN, 0);
    CHECK_EQ("third", r.focus_key(), "press focuses first, two repeats move twice");
    CHECK(r.ui.key_down(KEY_ENTER, 0, false));
    CHECK(r.ui.key_down(KEY_ENTER, 0, true), "the held confirm stays the UI's...");
    CHECK(r.ui.key_down(KEY_ENTER, 0, true));
    r.ui.key_up(KEY_ENTER, 0);
    CHECK_EQ(list("third"), clicks, "...but clicks once");
}

CASE(controller_actions_repeat_on_the_router_clock) {
    Strings clicks;
    InputRig r(menu(), 400, 300, {.controller_repeat_delay = 0.4, .controller_repeat_interval = 0.1});
    CHECK(r.ui.gamepad(PAD_DPAD_DOWN, true));
    CHECK_EQ("first", r.focus_key());
    r.ui.tick(0.39);
    CHECK_EQ("first", r.focus_key(), "not before the delay");
    r.ui.tick(0.02);
    CHECK_EQ("second", r.focus_key());
    r.ui.tick(0.1);
    CHECK_EQ("third", r.focus_key());
    CHECK(r.ui.gamepad(PAD_DPAD_DOWN, false));
    r.ui.tick(1);
    CHECK_EQ("third", r.focus_key(), "released: no more repeats");
    CHECK(r.el("third").has_state("focus-visible"));
    CHECK_EQ("GAMEPAD", r.ui.last_device());
    r.el("root").on("CLICK", [&](Event& e) { clicks.push_back(e.target.key()); });
    r.ui.gamepad(PAD_A, true);
    r.ui.tick(2);
    r.ui.gamepad(PAD_A, false);
    CHECK_EQ(list("third"), clicks, "confirm never repeats on a controller either");
}

CASE(a_modal_prompt_outranks_an_open_command_window_and_consumes_everything) {
    Doc doc = screen("t:ui/battle", box("root").style("width", 400).style("height", 300).kids(
        box("commands").kids(button("attack"), button("guard")),
        box("prompt").prop("focusScope", "modal").style("display", "none").kids(button("parry"))));
    Strings clicks;
    InputRig r(doc);
    r.press(KEY_DOWN);
    CHECK_EQ("attack", r.focus_key());
    r.el("prompt").set_style("display", "flex");
    r.frame();
    r.el("root").on("CLICK", [&](Event& e) { clicks.push_back(e.target.key()); });
    CHECK(r.press(KEY_ENTER));
    CHECK_EQ(list("parry"), clicks, "confirm answers the prompt, not the menu underneath");
    CHECK(r.press(87 /* W */), "a bound screen consumes every key: nothing leaks to gameplay");
    CHECK(r.ui.type_code_point('w'));
}

CASE(handlers_can_take_keys_before_defaults) {
    InputRig r(menu());
    r.ui.focus(r.el("first"), "KEYBOARD");
    r.el("root").on("KEY_DOWN", [&](Event& e) {
        if (e.key == KEY_DOWN) {
            e.prevent();
        }
    }, TRICKLE_DOWN);
    CHECK(r.press(KEY_DOWN), "prevented: still consumed");
    CHECK_EQ("first", r.focus_key(), "but focus did not move");
    r.el("root").on("NAVIGATE", [&](Event& e) { e.stop(); });
    CHECK(r.press(KEY_TAB));
    CHECK_EQ("first", r.focus_key(), "a NAVIGATE handler replaces the default move");
}

CASE(remapped_keys_drive_the_same_actions) {
    InputRig r(menu());
    r.ui.action_map(obj("ui.navigate.down", arr("key:87")));
    CHECK(r.press(87 /* W */));
    CHECK_EQ("first", r.focus_key());
    CHECK(r.press(87 /* W */));
    CHECK_EQ("second", r.focus_key());
    CHECK(!r.press(KEY_DOWN), "an unbound key does nothing in the UI, so it falls through");
    CHECK_EQ("second", r.focus_key());
}

CASE(window_focus_loss_forgets_held_keys_and_buttons) {
    InputRig r(menu(), 400, 300, {.controller_repeat_delay = 0.1, .controller_repeat_interval = 0.1});
    CHECK(r.ui.key_down(KEY_DOWN, 0, false));
    r.ui.gamepad(PAD_DPAD_DOWN, true);
    r.ui.window_focus_lost();
    CHECK(!r.ui.key_up(KEY_DOWN, 0), "the release after focus loss is not ours");
    CHECK(!r.ui.key_down(KEY_DOWN, 0, true), "nor a repeat");
    const std::string before = r.focus_key();
    r.ui.tick(1);
    CHECK_EQ(before, r.focus_key(), "controller repeat stopped");
    CHECK(!r.ui.gamepad(PAD_DPAD_DOWN, false));
}

CASE(tab_cycles_in_tree_order_and_wraps) {
    InputRig r(grid());
    Strings seen;
    for (int i = 0; i < 7; i++) {
        CHECK(r.press(KEY_TAB));
        seen.push_back(r.focus_key());
    }
    CHECK_EQ(list("a", "b", "c", "d", "e", "f", "a"), seen);
    CHECK(r.press(KEY_TAB, MOD_SHIFT));
    CHECK_EQ("f", r.focus_key(), "Shift+Tab goes back, wrapping");
}

CASE(positive_tab_index_comes_first_and_negative_is_skipped) {
    Doc doc = screen("t:ui/tabindex", box("root").style("width", 400).style("height", 300).kids(
        button("x"), button("y").prop("tabIndex", 2), button("z").prop("tabIndex", 1), button("w").prop("tabIndex", -1)));
    InputRig r(doc);
    const Strings order = keys(r.ui.tab_order());
    CHECK_EQ(list("z", "y", "x"), order);
    r.click("w");
    CHECK_EQ("w", r.focus_key(), "a negative tabIndex is still focusable by pointer");
}

CASE(arrows_move_spatially_without_wrapping) {
    InputRig r(grid());
    r.press(KEY_RIGHT);
    CHECK_EQ("a", r.focus_key(), "the first navigation focuses the first element");
    r.press(KEY_RIGHT);
    CHECK_EQ("b", r.focus_key());
    r.press(KEY_DOWN);
    CHECK_EQ("e", r.focus_key(), "straight down stays in the column");
    r.press(KEY_RIGHT);
    CHECK_EQ("f", r.focus_key());
    CHECK(r.press(KEY_RIGHT), "at the edge the key is still the UI's");
    CHECK_EQ("f", r.focus_key(), "no wrap-around");
    r.press(KEY_UP);
    CHECK_EQ("c", r.focus_key());
}

CASE(explicit_neighbours_override_the_spatial_search) {
    Doc doc = screen("t:ui/explicit", box("root").style("width", 400).style("height", 300).kids(
        box("row").style("flex-direction", "row").kids(button("a").prop("navRight", "c"), button("b"), button("c")),
        button("d").prop("navUp", "missing")));
    InputRig r(doc);
    r.ui.focus(r.el("a"), "KEYBOARD");
    r.press(KEY_RIGHT);
    CHECK_EQ("c", r.focus_key());
    r.ui.focus(r.el("d"), "KEYBOARD");
    r.press(KEY_UP);
    CHECK_EQ("a", r.focus_key(), "a missing target falls back to the spatial search");
    CHECK(r.ui.has("NAV_TARGET_MISSING"));
}

CASE(navigation_groups_are_preferred_before_the_whole_scope) {
    // Two columns; the left one is a group. Down from l1 reaches l2 even though r1 is closer below-right.
    Doc doc = screen("t:ui/groups", box("root").style("width", 400).style("height", 300)
        .style("flex-direction", "row").kids(
            box("left").prop("focusScope", "group").kids(button("l1"), box("gap").style("height", 80), button("l2")),
            box("right").style("margin-top", 35).kids(button("r1"))));
    InputRig r(doc);
    r.ui.focus(r.el("l1"), "KEYBOARD");
    r.press(KEY_DOWN);
    CHECK_EQ("l2", r.focus_key());
}

CASE(keyboard_focus_is_visible_pointer_focus_is_not) {
    InputRig r(grid());
    r.click("b");
    CHECK(r.el("b").has_state("focus"));
    CHECK(!r.el("b").has_state("focus-visible"));
    CHECK(!r.ui.focus_visible());
    r.press(KEY_RIGHT);
    CHECK_EQ("c", r.focus_key());
    CHECK(r.el("c").has_state("focus-visible"));
    r.click("a");
    CHECK(!r.el("a").has_state("focus-visible"));
}

CASE(a_key_press_on_pointer_focus_first_reveals_it) {
    Doc doc = screen("t:ui/reveal", box("root").style("width", 400).style("height", 300).kids(button("only")));
    InputRig r(doc);
    r.click("only");
    r.press(KEY_DOWN);
    CHECK_EQ("only", r.focus_key());
    CHECK(r.el("only").has_state("focus-visible"));
}

CASE(submit_clicks_the_focused_element_once) {
    Strings clicks;
    InputRig r(grid());
    r.el("root").on("CLICK", [&](Event& e) { clicks.push_back(e.target.key()); });
    CHECK(!r.press(KEY_ENTER), "nothing focused: Enter is not the UI's");
    r.press(KEY_TAB);
    CHECK(r.press(KEY_ENTER));
    CHECK_EQ(list("a"), clicks);
    CHECK_EQ("KEYBOARD", r.ui.last_device());
}

CASE(disabling_or_hiding_the_focused_element_moves_focus_to_the_next_one) {
    InputRig r(grid());
    r.ui.focus(r.el("b"), "KEYBOARD");
    r.el("b").set_enabled(false);
    r.frame();
    CHECK_EQ("c", r.focus_key(), "disabled: focus moves on to what followed");
    CHECK(r.el("c").has_state("focus-visible"), "and stays visible for a keyboard player");
    r.el("c").set_style("display", "none");
    r.frame();
    CHECK_EQ("d", r.focus_key(), "collapsed");
    r.el("d").set_style("visibility", "hidden");
    r.frame();
    CHECK_EQ("e", r.focus_key(), "hidden");
    r.el("e").remove();
    r.el("f").remove();
    r.frame();
    CHECK_EQ("a", r.focus_key(), "removed with nothing after: focus goes back to the previous focusable");
}

CASE(removing_the_last_focusable_clears_focus) {
    Doc doc = screen("t:ui/last", box("root").style("width", 400).style("height", 300).kids(button("solo")));
    InputRig r(doc);
    r.ui.focus(r.el("solo"), "KEYBOARD");
    r.el("solo").remove();
    r.frame();
    CHECK_NULL(r.ui.focused());
}

CASE(live_reload_keeps_focus_on_the_rebuilt_element) {
    Doc doc = grid();
    InputRig r(doc);
    r.ui.focus(r.el("e"), "KEYBOARD");
    r.ui.reload(doc);
    r.frame();
    CHECK_EQ("e", r.focus_key());
    CHECK(r.el("e").has_state("focus"), "the twin carries :focus");
    r.press(KEY_LEFT);
    CHECK_EQ("d", r.focus_key(), "and navigation continues from it");
}

CASE(navigating_into_a_scroll_view_reveals_the_focused_item) {
    N view = node("view", "ScrollView").style("width", 100).style("height", 70);
    for (int i = 0; i < 6; i++) {
        view.kids(button("i" + std::to_string(i)).style("flex-shrink", 0));
    }
    Doc doc = screen("t:ui/reveal-scroll",
        box("root").style("width", 400).style("height", 300).kids(view)).with_features(list("ui-scroll"));
    InputRig r(doc);
    for (int i = 0; i < 5; i++) {
        r.press(KEY_DOWN);
    }
    CHECK_EQ("i4", r.focus_key());
    const Element v = r.el("view");
    CHECK(v.scroll_y() > 0);
    CHECK(r.el("i4").rect().bottom() <= v.rect().bottom() + 0.01f, "the focused item is inside the view");
}

CASE(focused_elements_only_come_from_focusable_widgets) {
    InputRig r(grid());
    CHECK(!r.ui.focus(r.el("row1"), "PROGRAM"), "a Box does not take focus");
    r.el("row1").set_prop("focusable", true);
    CHECK(r.ui.focus(r.el("row1"), "PROGRAM"));
    r.el("a").set_prop("focusable", false);
    CHECK(!r.ui.focus(r.el("a"), "PROGRAM"));
}

CASE(an_unknown_scope_value_is_a_property_error) {
    N n = node("bad", "Box").prop("focusScope", "window");
    Doc doc = screen("t:ui/badscope", box("root"));
    InputRig r(doc);
    r.el("root").insert_child(-1, n);
    CHECK(r.ui.has("PROPERTY_TYPE"));
}

CASE(a_modal_takes_focus_traps_tab_and_restores_focus_when_it_closes) {
    InputRig r(menu_and_dialog());
    r.press(KEY_TAB);
    CHECK_EQ("open", r.focus_key());
    show(r, "dialog");
    CHECK_EQ("ok", r.focus_key(), "autofocus inside the modal");
    r.press(KEY_TAB);
    CHECK_EQ("cancel", r.focus_key(), "tab wraps inside the dialog");
    r.press(KEY_TAB);
    CHECK_EQ("ok", r.focus_key());
    CHECK(!r.ui.focus(r.el("other"), "PROGRAM"), "outside the modal cannot be focused");
    hide(r, "dialog");
    CHECK_EQ("open", r.focus_key(), "focus returns to the element that had it");
    CHECK(r.el("open").has_state("focus-visible"), "with its indication");
}

CASE(a_modal_blocks_pointer_input_outside_it_and_swallows_keys) {
    Strings clicks;
    InputRig r(menu_and_dialog());
    show(r, "dialog");
    r.el("root").on("CLICK", [&](Event& e) { clicks.push_back(e.target.key()); });
    CHECK(r.click("other"), "blocked, but consumed: nothing reaches the world");
    CHECK(r.ui.pointer_down(390, 290, PRIMARY, 0), "even on empty space");
    r.ui.pointer_up(390, 290, PRIMARY, 0);
    r.click("cancel");
    CHECK_EQ(list("cancel"), clicks);
    CHECK(!r.el("other").has_state("hover"), "no hover under a modal");
    CHECK(r.press(290 /* F1 */), "a modal swallows every key");
}

CASE(cancel_bubbles_to_the_dialog_so_it_can_close) {
    InputRig r(menu_and_dialog());
    r.press(KEY_TAB);
    show(r, "dialog");
    r.el("dialog").on("CANCEL", [&](Event& e) {
        r.el("dialog").set_style("display", "none");
        e.stop();
    });
    CHECK(r.press(KEY_ESCAPE));
    CHECK_EQ("open", r.focus_key());
    CHECK_NULL(r.ui.active_modal());
    CHECK(!r.press(KEY_ESCAPE), "with no modal and nothing to dismiss, Escape is the host's");
}

CASE(nested_modals_restore_in_order) {
    Doc doc = screen("t:ui/nested", box("root").style("width", 400).style("height", 300).kids(
        button("base"),
        box("d1").prop("focusScope", "modal").style("display", "none").kids(button("d1b"),
            box("d2").prop("focusScope", "modal").style("display", "none").kids(button("d2b")))));
    InputRig r(doc);
    r.press(KEY_TAB);
    show(r, "d1");
    CHECK_EQ("d1b", r.focus_key());
    show(r, "d2");
    CHECK_EQ("d2b", r.focus_key());
    hide(r, "d2");
    CHECK_EQ("d1b", r.focus_key());
    hide(r, "d1");
    CHECK_EQ("base", r.focus_key());
}

CASE(removing_the_modal_also_restores_focus) {
    InputRig r(menu_and_dialog());
    r.press(KEY_TAB);
    show(r, "dialog");
    r.el("dialog").remove();
    r.frame();
    CHECK_EQ("open", r.focus_key());
}

CASE(an_outside_press_dismisses_the_popup_and_is_consumed) {
    Strings clicks;
    Strings reasons;
    InputRig r(dropdown());
    r.click("opener");
    show(r, "list");
    CHECK_EQ("item1", r.focus_key(), "focus moves into the popup");
    r.el("root").on("CLICK", [&](Event& e) { clicks.push_back(e.target.key()); });
    r.el("list").on("DISMISS", [&](Event& e) { reasons.push_back(e.reason); });
    CHECK(r.click("elsewhere"));
    CHECK_EQ(list(), clicks, "the dismissing press activates nothing");
    CHECK_EQ(list("OUTSIDE_POINTER"), reasons);
    CHECK(!r.el("list").is_visible());
    CHECK_EQ("opener", r.focus_key(), "focus returns to the opener");
}

CASE(escape_dismisses_and_prevent_default_keeps_it_open) {
    bool keep = true;
    InputRig r(dropdown());
    show(r, "list");
    r.el("list").on("DISMISS", [&](Event& e) {
        if (keep) {
            e.prevent();
        }
    });
    CHECK(r.press(KEY_ESCAPE));
    CHECK(r.el("list").is_visible(), "a handler kept it open");
    keep = false;
    CHECK(r.press(KEY_ESCAPE));
    CHECK(!r.el("list").is_visible());
    r.ui.show_popup(r.el("list"));
    r.frame();
    CHECK(r.el("list").is_visible(), "showPopup undoes the dismissal's display: none");
}

CASE(pressing_the_anchor_closes_a_code_opened_popup_without_reopening_it) {
    Doc doc = screen("t:ui/anchor", box("root").style("width", 400).style("height", 300).kids(
        button("opener"),
        box("menu").style("position", "absolute").style("left", 0).style("top", 100).style("width", 100)
            .kids(button("m1"))));
    Strings reasons;
    int opens = 0;
    InputRig r(doc);
    r.el("opener").on("CLICK", [&](Event&) { opens++; });
    r.ui.open_popup(r.el("menu"), r.el("opener"), [&](std::string reason) { reasons.push_back(reason); });
    CHECK(r.click("opener"));
    CHECK_EQ(list("OUTSIDE_POINTER"), reasons);
    CHECK_EQ(0, opens, "the anchor press only closed the popup");
    CHECK(!r.ui.is_open(r.el("menu")));
}

CASE(window_focus_loss_dismisses_popups) {
    InputRig r(dropdown());
    show(r, "list");
    r.ui.window_focus_lost();
    r.frame();
    CHECK(!r.el("list").is_visible());
}

CASE(popups_above_a_modal_stay_usable) {
    Doc doc = screen("t:ui/modal-popup", box("root").style("width", 400).style("height", 300).kids(
        box("dialog").prop("focusScope", "modal").style("width", 300).style("height", 200).kids(
            button("pick"),
            box("choices").prop("focusScope", "popup").style("display", "none").style("position", "absolute")
                .style("left", 0).style("top", 60).kids(button("c1")))));
    Strings clicks;
    InputRig r(doc);
    show(r, "choices");
    r.el("root").on("CLICK", [&](Event& e) { clicks.push_back(e.target.key()); });
    r.click("c1");
    CHECK_EQ(list("c1"), clicks);
}
