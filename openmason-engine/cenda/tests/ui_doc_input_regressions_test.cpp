// Regressions for the input router: keyboard layouts and AltGr, pointer and drag pairing, reloads,
// tooltips, stacked documents, and the committed game-host replay.
#include "ui_doc_rig.hpp"

#include <algorithm>
#include <sstream>
#include <stdexcept>

using namespace doc_rig;

static constexpr int KEY_Q = 81;
static constexpr int KEY_LEFT_SHIFT = 340;
static constexpr int KEY_KP_1 = 321;
static constexpr int KEY_F2 = 291;
static constexpr int CTRL_ALT = MOD_CONTROL | MOD_ALT;

// --- InputHardeningTest: keyboard layouts and AltGr ---------------------------------------------------------------------------------

static Doc form() {
    return screen("t:ui/form", box("root").style("width", 400).style("height", 300).style("picking-mode", "ignore").kids(
        node("field", "TextField").prop("text", "abc").style("width", 200).style("height", 30),
        node("ok", "Button").style("width", 60).style("height", 30)));
}

static void focus_field(InputRig& r) {
    CHECK(r.ui.focus(r.el("field"), "MOUSE"));
    r.frame();
    const TextField field = r.ui.text_field(r.el("field"));
    field.select(utf16_length(field.text()), utf16_length(field.text()));
}

static std::string field_text(InputRig& r) {
    return r.el("field").text("text");
}

CASE(alt_gr_is_typing_not_a_shortcut) {
    InputRig r(form());
    focus_field(r);
    CHECK(r.ui.key_down(KEY_A, CTRL_ALT, false), "AltGr+A belongs to the field");
    r.ui.key_up(KEY_A, CTRL_ALT);
    CHECK(r.ui.type("ą"));
    CHECK_EQ("abcą", field_text(r), "AltGr+A must not select all before its character arrives");
    CHECK(r.ui.key_down(KEY_Z, CTRL_ALT, false));
    r.ui.key_up(KEY_Z, CTRL_ALT);
    r.ui.type("ż");
    CHECK_EQ("abcąż", field_text(r), "AltGr+Z must not undo");
    CHECK(r.ui.key_down(KEY_Q, CTRL_ALT, false), "AltGr+Q (@ on German) must not reach gameplay as Q");
}

CASE(plain_control_shortcuts_still_work) {
    InputRig r(form());
    focus_field(r);
    r.ui.type("x");
    CHECK_EQ("abcx", field_text(r));
    CHECK(r.press(KEY_Z, MOD_CONTROL));
    CHECK_EQ("abc", field_text(r), "Ctrl+Z undoes (hosts pass layout-translated keys)");
}

// --- InputHardeningTest: what a focused field keeps ----------------------------------------------------------------------------------

CASE(typing_modifiers_and_keypad_stay_with_a_focused_field) {
    {
        InputRig r(form());
        focus_field(r);
        CHECK(r.ui.key_down(KEY_LEFT_SHIFT, MOD_SHIFT, false), "a Shift for a capital must not sneak");
        CHECK(r.ui.key_up(KEY_LEFT_SHIFT, 0));
        CHECK(r.ui.key_down(KEY_KP_1, 0, false), "keypad digits are typing");
        r.ui.key_up(KEY_KP_1, 0);
        CHECK(!r.ui.key_down(KEY_F2, 0, false), "function keys (screenshots) pass through");
        r.ui.key_up(KEY_F2, 0);
    }
    {
        InputRig r(form());
        CHECK(!r.ui.key_down(KEY_LEFT_SHIFT, MOD_SHIFT, false), "without a field Shift is gameplay's");
    }
}

// --- InputHardeningTest: pointer pairing, click counts, held state --------------------------------------------------------------------

CASE(a_right_press_the_world_took_during_a_text_capture_gets_its_release) {
    InputRig r(form());
    CHECK(r.ui.pointer_down(r.cx("field"), r.cy("field"), PRIMARY, 0));
    CHECK_EQ(r.el("field"), r.ui.pointer_capture(), "a text field captures for drag selection");
    CHECK(!r.ui.pointer_down(350, 250, SECONDARY, 0), "the world took the right press");
    CHECK(!r.ui.pointer_up(350, 250, SECONDARY, 0),
          "so its release is the world's too, or the right button sticks");
    CHECK(r.ui.pointer_up(r.cx("field"), r.cy("field"), PRIMARY, 0),
          "the primary release ends the capture and is the UI's");
    CHECK_NULL(r.ui.pointer_capture());
}

CASE(click_counts_do_not_mix_buttons) {
    std::vector<int> counts;
    InputRig r(form());
    r.el("ok").on("POINTER_DOWN", [&](Event& e) { counts.push_back(e.clicks); });
    const float x = r.cx("ok");
    const float y = r.cy("ok");
    r.ui.pointer_down(x, y, PRIMARY, 0);
    r.ui.pointer_up(x, y, PRIMARY, 0);
    r.ui.pointer_down(x, y, SECONDARY, 0);
    r.ui.pointer_up(x, y, SECONDARY, 0);
    r.ui.pointer_down(x, y, SECONDARY, 0);
    r.ui.pointer_up(x, y, SECONDARY, 0);
    const std::vector<int> expected{1, 1, 2};
    CHECK_EQ(expected, counts, "left then right is two single clicks; right, right is a double");
}

CASE(moves_carry_held_buttons_and_modifiers) {
    std::vector<Event> moves;
    InputRig r(form());
    r.el("ok").on("POINTER_MOVE", [&](Event& e) { moves.push_back(e); });
    const float x = r.cx("ok");
    const float y = r.cy("ok");
    r.ui.key_down(KEY_LEFT_SHIFT, 0, false);  // GLFW may report the bit only from the next event
    r.ui.pointer_down(x, y, SECONDARY, MOD_SHIFT);
    r.ui.pointer_move(x + 1, y);
    const Event m = moves.back();
    CHECK(m.is_held(SECONDARY), "right-drag distribution needs the held button");
    CHECK(!m.is_held(PRIMARY));
    CHECK_EQ(static_cast<int>(MOD_SHIFT), m.mods & MOD_SHIFT, "and Shift-drag needs the modifier");
    r.ui.pointer_up(x + 1, y, SECONDARY, MOD_SHIFT);
    r.ui.key_up(KEY_LEFT_SHIFT, MOD_SHIFT);
    r.ui.pointer_move(x + 2, y);
    CHECK_EQ(0, moves.back().buttons);
    CHECK_EQ(0, moves.back().mods);
}

// --- InputHardeningTest: drag and drop ------------------------------------------------------------------------------

static Doc hardening_slots() {
    return screen("t:ui/slots", box("root").style("width", 400).style("height", 300).style("flex-direction", "row").kids(
        node("from", "Box").prop("draggable", true).prop("focusable", true).style("width", 50).style("height", 50),
        box("gap").style("width", 100),
        node("to", "Box").prop("focusable", true).style("width", 50).style("height", 50)));
}

static std::string count_text(const std::map<std::string, int>& counts) {
    std::string out = "{";
    bool first = true;
    for (const auto& [key, value] : counts) {
        if (!first) out += ", ";
        first = false;
        out += key + "=" + std::to_string(value);
    }
    return out + "}";
}

// "to" accepts and takes the stack; records the counts and the outcomes seen at DRAG_END.
static void hardening_wire(InputRig& r, std::map<std::string, int>& counts, Strings& ends) {
    counts = {{"from", 5}, {"to", 0}};
    r.el("from").on("DRAG_START", [&](Event& e) { e.set_payload("from"); });
    r.el("to").on("DRAG_OVER", [&](Event& e) { e.accept_drop(); });
    r.el("to").on("DRAG_DROP", [&](Event&) {
        counts["to"] += counts["from"];
        counts["from"] = 0;
    });
    r.el("from").on("DRAG_END", [&](Event& e) { ends.push_back(e.drag.outcome()); });
}

CASE(a_controller_pick_up_is_moved_by_navigation_and_dropped_with_submit) {
    std::map<std::string, int> counts;
    Strings ends;
    InputRig r(hardening_slots());
    hardening_wire(r, counts, ends);
    r.ui.focus(r.el("from"), "GAMEPAD");
    Drag s = r.ui.start_drag(r.el("from"), "from", "GAMEPAD");
    CHECK_EQ("GAMEPAD", s.device());
    CHECK(r.ui.gamepad(PAD_DPAD_RIGHT, true));
    r.ui.gamepad(PAD_DPAD_RIGHT, false);
    CHECK_EQ("to", r.ui.focused().key());
    CHECK_EQ(r.el("to"), s.acceptor(), "focus navigation sent DRAG_OVER to the newly focused slot");
    CHECK(r.ui.gamepad(PAD_A, true), "A drops instead of clicking the slot");
    r.ui.gamepad(PAD_A, false);
    const std::map<std::string, int> expected{{"from", 0}, {"to", 5}};
    CHECK_EQ(count_text(expected), count_text(counts));
    CHECK_EQ(list("DROPPED"), ends);
    CHECK(is_null(r.ui.last_click()), "the drop was not also a click");
}

CASE(a_drop_stays_current_for_its_late_reply_until_superseded) {
    {
        std::map<std::string, int> counts;
        Strings ends;
        InputRig r(hardening_slots());
        hardening_wire(r, counts, ends);
        r.ui.pointer_down(r.cx("from"), r.cy("from"), PRIMARY, 0);
        r.ui.pointer_move(r.cx("from") + 20, r.cy("from"));
        r.ui.pointer_move(r.cx("to"), r.cy("to"));
        Drag dropped = r.ui.drag();
        r.ui.pointer_up(r.cx("to"), r.cy("to"), PRIMARY, 0);
        CHECK(!dropped.is_live());
        CHECK(dropped.is_current(), "the server-confirmed move must still apply");
        Drag next = r.ui.start_drag(r.el("from"), "from", "PROGRAM");
        CHECK(!dropped.is_current(), "a newer drag supersedes the reply");
        r.ui.screen_closed();
        CHECK(!next.is_current(), "a cancelled drag is never current");

        Drag cancelled = r.ui.start_drag(r.el("from"), "from", "PROGRAM");
        r.ui.cancel_drag("PROGRAM");
        CHECK(!cancelled.is_current());
    }
    {
        std::map<std::string, int> counts;
        Strings ends;
        InputRig r(hardening_slots());
        hardening_wire(r, counts, ends);
        r.ui.pointer_down(r.cx("from"), r.cy("from"), PRIMARY, 0);
        r.ui.pointer_move(r.cx("from") + 20, r.cy("from"));
        r.ui.pointer_move(r.cx("to"), r.cy("to"));
        Drag dropped = r.ui.drag();
        r.ui.pointer_up(r.cx("to"), r.cy("to"), PRIMARY, 0);
        r.ui.screen_closed();
        CHECK(!dropped.is_current(), "a closed screen supersedes it too");
    }
}

CASE(a_drag_follows_a_slot_that_was_rebuilt_under_the_same_key) {
    std::map<std::string, int> counts;
    Strings ends;
    InputRig r(hardening_slots());
    hardening_wire(r, counts, ends);
    r.ui.pointer_down(r.cx("from"), r.cy("from"), PRIMARY, 0);
    r.ui.pointer_move(r.cx("from") + 20, r.cy("from"));
    r.ui.pointer_move(r.cx("to"), r.cy("to"));
    Drag s = r.ui.drag();
    Element old = r.el("to");
    old.remove();  // an inventory sync re-renders the slot
    Element twin = r.el("root").insert_child(2, node("to", "Box").prop("focusable", true)
        .style("width", 50).style("height", 50));
    // The re-render wires the new slot like the old one.
    twin.on("DRAG_OVER", [&](Event& e) { e.accept_drop(); });
    r.frame();
    CHECK(!(old == twin));
    CHECK_EQ(twin, r.el("to"));
    CHECK(s.is_live(), "the rebuild must not cancel the drag");
    CHECK_EQ(twin, s.acceptor(), "the acceptance follows the key");
    r.ui.pointer_up(r.cx("to"), r.cy("to"), PRIMARY, 0);
    CHECK_EQ("DROPPED", s.outcome());
    CHECK_EQ(twin, s.drop_target());
    CHECK_EQ(list("DROPPED"), ends);
}

// --- InputHardeningTest: stacked documents ---------------------------------------------------------------------------

// A host offers every event to its documents top-down and stops at the first that consumes it.
static InputRig* offer(std::vector<InputRig*> top_down, std::function<bool(InputRig&)> event) {
    for (InputRig* r : top_down) {
        if (event(*r)) return r;
    }
    return nullptr;
}

CASE(a_modal_in_a_lower_document_still_owns_input_under_a_non_modal_document) {
    Doc lower = screen("t:ui/lower", box("root").style("width", 400).style("height", 300)
        .style("picking-mode", "ignore")
        .kids(node("behind", "Button").style("width", 60).style("height", 30),
            box("dialog").prop("focusScope", "modal").style("width", 200).style("height", 100)
                .kids(node("yes", "Button").style("width", 60).style("height", 30))));
    Doc upper = screen("t:ui/hud", box("root").style("width", 400).style("height", 300)
        .style("picking-mode", "ignore")
        .kids(node("hudButton", "Button").style("width", 40).style("height", 20)));
    InputRig low(lower);
    InputRig up(upper);
    std::vector<InputRig*> top_down{&up, &low};
    CHECK(!is_null(low.ui.active_modal()), "the modal opened");
    // Press on empty space: the HUD lets it through, the modal blocks it.
    CHECK(offer(top_down, [](InputRig& r) { return r.ui.pointer_down(390, 290, PRIMARY, 0); }) == &low);
    CHECK(offer(top_down, [](InputRig& r) { return r.ui.pointer_up(390, 290, PRIMARY, 0); }) == &low);
    // A key: the HUD has no focus, the modal takes it, gameplay never sees it.
    CHECK(offer(top_down, [](InputRig& r) { return r.ui.key_down(87, 0, false); }) == &low);
    CHECK(offer(top_down, [](InputRig& r) { return r.ui.key_up(87, 0); }) == &low);
    // A press on the HUD's own button is the HUD's; the modal underneath is not involved.
    CHECK(offer(top_down, [&](InputRig& r) {
        return r.ui.pointer_down(up.cx("hudButton"), up.cy("hudButton"), PRIMARY, 0);
    }) == &up);
    CHECK(offer(top_down, [&](InputRig& r) {
        return r.ui.pointer_up(up.cx("hudButton"), up.cy("hudButton"), PRIMARY, 0);
    }) == &up);
    CHECK_EQ("hudButton", up.ui.last_click().key());
}

// --- ReviewRegressionTest: pairing, re-entrancy, reload, tooltips ----------------------------------------------------

static N review_button(const std::string& id) {
    return node(id, "Button").style("width", 60).style("height", 30);
}

static Doc review_menu() {
    return screen("t:ui/review", box("root").style("width", 400).style("height", 300).style("picking-mode", "ignore").kids(
        review_button("a").prop("tooltip", "Attack"), review_button("b"),
        box("dialog").prop("focusScope", "modal").style("display", "none").kids(review_button("ok"))));
}

CASE(a_release_is_the_uis_only_when_its_press_was) {
    InputRig r(review_menu());
    CHECK(!r.ui.pointer_down(300, 250, PRIMARY, 0), "the world took the press");
    CHECK(!r.ui.pointer_up(r.cx("a"), r.cy("a"), PRIMARY, 0),
          "so the world must get the release, or its button stays down");
    CHECK_NULL(r.ui.last_click());
}

CASE(a_key_pressed_before_a_modal_opened_is_released_to_its_owner) {
    InputRig r(review_menu());
    CHECK(!r.ui.key_down(87, 0, false), "W walks");
    r.el("dialog").set_style("display", "flex");
    r.frame();
    CHECK(!r.ui.key_down(87, 0, true), "its repeat is still gameplay's");
    CHECK(!r.ui.key_up(87, 0), "and so is its release");
    CHECK(r.ui.key_down(87, 0, false), "a new press belongs to the modal");
    CHECK(r.ui.key_up(87, 0));
}

CASE(keyboard_focus_shows_the_tooltip_even_though_keys_hide_hover) {
    InputRig r(review_menu());
    r.press(KEY_TAB);
    CHECK_EQ("a", r.focus_key());
    r.ui.tick(0.01);
    const auto tip = r.ui.tooltip();
    CHECK(!is_null(tip), "focus tooltip");
    CHECK_EQ("Attack", tip->text);
    CHECK(tip->from_focus);
    r.press(KEY_TAB);
    r.ui.tick(0.01);
    CHECK(is_null(r.ui.tooltip()), "b has no tooltip");
}

CASE(a_hover_tooltip_waits_for_its_delay_and_a_press_hides_it) {
    InputRig r(review_menu());
    r.ui.pointer_move(r.cx("a"), r.cy("a"));
    r.ui.tick(0.3);
    CHECK_NULL(r.ui.tooltip());
    r.ui.tick(0.3);
    CHECK_EQ("Attack", r.ui.tooltip()->text);
    r.ui.pointer_down(r.cx("a"), r.cy("a"), PRIMARY, 0);
    r.ui.tick(1);
    const auto tip = r.ui.tooltip();
    CHECK(!tip.has_value() || tip->from_focus,
          "no hover tooltip after a press until the pointer moves to another element");
}

CASE(a_prevented_child_dismiss_keeps_its_parent_popup_open) {
    Doc doc = screen("t:ui/sub", box("root").style("width", 400).style("height", 300).kids(
        review_button("outside"),
        box("menu").prop("focusScope", "popup").style("display", "none").kids(review_button("m1"),
            box("sub").prop("focusScope", "popup").style("display", "none").kids(review_button("s1")))));
    InputRig r(doc);
    r.el("menu").set_style("display", "flex");
    r.frame();
    r.el("sub").set_style("display", "flex");
    r.frame();
    r.el("sub").on("DISMISS", [](Event& e) { e.prevent(); });
    CHECK(r.click("outside"), "the press is still consumed");
    CHECK(r.el("sub").is_visible());
    CHECK(r.el("menu").is_visible(), "the parent stays open under a submenu that refused");
}

static Doc review_slots() {
    return screen("t:ui/drag2", box("root").style("width", 400).style("height", 300).style("flex-direction", "row").kids(
        node("from", "Box").prop("draggable", true).style("width", 50).style("height", 50),
        box("gap").style("width", 100), node("to", "Box").style("width", 50).style("height", 50)));
}

CASE(a_handler_that_cancels_the_drag_mid_negotiation_ends_it_once) {
    Strings ends;
    InputRig r(review_slots());
    r.el("from").on("DRAG_START", [&](Event& e) { e.set_payload("x"); });
    r.el("from").on("DRAG_END", [&](Event& e) { ends.push_back(e.drag.cancel_reason()); });
    r.el("to").on("DRAG_ENTER", [&](Event&) { r.ui.cancel_interactions("DISCONNECT"); });
    r.ui.pointer_down(r.cx("from"), r.cy("from"), PRIMARY, 0);
    r.ui.pointer_move(r.cx("gap"), r.cy("gap"));
    r.ui.pointer_move(r.cx("to"), r.cy("to"));
    r.ui.pointer_up(r.cx("to"), r.cy("to"), PRIMARY, 0);
    CHECK_EQ(list("DISCONNECT"), ends);
}

CASE(a_drop_handler_that_throws_leaves_the_payload_with_its_source) {
    Strings ends;
    InputRig r(review_slots());
    r.el("from").on("DRAG_START", [&](Event& e) { e.set_payload("x"); });
    r.el("from").on("DRAG_END", [&](Event& e) {
        ends.push_back(e.drag.outcome() + ":" + e.drag.cancel_reason());
    });
    r.el("to").on("DRAG_OVER", [&](Event& e) { e.accept_drop(); });
    r.el("to").on("DRAG_DROP", [&](Event&) { throw std::logic_error("server said no"); });
    r.ui.pointer_down(r.cx("from"), r.cy("from"), PRIMARY, 0);
    r.ui.pointer_move(r.cx("to"), r.cy("to"));
    r.ui.pointer_up(r.cx("to"), r.cy("to"), PRIMARY, 0);
    CHECK_EQ(list("CANCELLED:REJECTED"), ends);
}

static Doc review_field() {
    return screen("t:ui/f", box("root").style("width", 400).style("height", 300).kids(
        node("name", "TextField").prop("text", "two\nlines").style("width", 200).style("height", 30)))
        .with_features(list("ui-input"));
}

CASE(a_value_that_normalizes_differently_does_not_reset_the_caret_every_frame) {
    InputRig r(review_field());
    r.click("name");
    const TextField tf = r.ui.text_field(r.el("name"));
    r.press(KEY_HOME);
    r.frame();
    r.frame();
    CHECK_EQ(0, tf.caret(), "the caret stays where the player put it");
}

CASE(live_reload_keeps_a_focused_field_editable) {
    Doc doc = review_field();
    InputRig r(doc);
    r.click("name");
    r.ui.reload(doc);
    r.frame();
    r.press(KEY_ESCAPE);
    CHECK_EQ("two\nlines", r.el("name").text("text"), "Escape must not erase the field after a reload");
    CHECK(r.ui.text_field(r.el("name")).focused());
}

CASE(reloading_mid_press_leaves_no_stuck_active_state) {
    Doc doc = review_menu();
    InputRig r(doc);
    r.ui.pointer_down(r.cx("a"), r.cy("a"), PRIMARY, 0);
    r.ui.reload(doc);
    r.frame();
    r.ui.pointer_up(r.cx("a"), r.cy("a"), PRIMARY, 0);
    r.frame();
    Element a = r.el("a");
    CHECK(!a.has_state("active"));
    r.ui.pointer_move(350, 250);
    r.frame();
    CHECK(!a.has_state("hover"), "and no stuck hover either");
}

// --- InputReplayTest: the game host only -----------------------------------------------------------------------------

static N replay_button(const std::string& id, const std::string& caption) {
    return node(id, "Button").style("width", 100).style("height", 24).kids(label(id + "_text", caption));
}

static Doc settings_screen() {
    N rows = node("list", "ScrollView").style("width", 120).style("height", 60);
    for (int i = 0; i < 6; ++i) {
        N row = replay_button("row" + std::to_string(i), "Row " + std::to_string(i));
        row.style("flex-shrink", 0);
        rows.kids(row);
    }
    Doc doc = screen("t:ui/replay", box("root").style("width", "100%").style("height", "100%")
        .style("flex-direction", "row").style("column-gap", 12).style("picking-mode", "ignore").kids(
            box("menu").style("row-gap", 4).kids(replay_button("play", "Play"), replay_button("options", "Options"),
                replay_button("quit", "Quit")),
            box("form").style("row-gap", 4).kids(
                node("name", "TextField").prop("pattern", "[A-Za-z ]+").prop("placeholder", "Name")
                    .style("width", 140).style("height", 24),
                replay_button("apply", "Apply"), rows),
            box("dialog").prop("focusScope", "modal").style("display", "none").style("position", "absolute")
                .style("left", 150).style("top", 150).style("width", 200).style("height", 60)
                .style("flex-direction", "row").kids(replay_button("yes", "Yes"), replay_button("no", "No"))));
    return doc.with_features(list("ui-input", "ui-scroll"));
}

// Quit opens the dialog; any answer or Cancel closes it.
static void replay_wire(Ui& ui) {
    ui.find("quit").on("CLICK", [&](Event&) { ui.find("dialog").set_style("display", "flex"); });
    const auto close = [&](Event& e) {
        ui.find("dialog").set_style("display", "none");
        e.stop();
    };
    ui.find("yes").on("CLICK", close);
    ui.find("no").on("CLICK", close);
    ui.find("dialog").on("CANCEL", close);
}

struct ReplayToken {
    std::string text;
    float value = 0;
    bool numeric = false;
};

static std::string replay_strip(const std::string& line) {
    const std::string whitespace = " \t\r\n";
    const auto first = line.find_first_not_of(whitespace);
    if (first == std::string::npos) return {};
    const auto last = line.find_last_not_of(whitespace);
    return line.substr(first, last - first + 1);
}

static Strings replay_lines(const std::string& bytes) {
    std::istringstream input(bytes);
    Strings out;
    std::string line;
    while (std::getline(input, line)) out.push_back(line);
    return out;
}

static std::string replay_pad_text(std::string value, std::size_t width) {
    if (value.size() < width) value.append(width - value.size(), ' ');
    return value;
}

static std::string replay_event_list(const Strings& events) {
    std::string out = "[";
    for (std::size_t i = 0; i < events.size(); ++i) {
        if (i != 0) out += ", ";
        out += events[i];
    }
    return out + "]";
}

// Replaces @key by the centre of the element as two floats, without formatting the numbers.
static std::vector<ReplayToken> replay_resolve(const std::string& line, Ui& ui) {
    std::istringstream input(line);
    std::vector<ReplayToken> out;
    std::string token;
    while (input >> token) {
        if (token.front() == '@' && line.rfind("text", 0) != 0) {
            const Element e = ui.find(token.substr(1));
            if (is_null(e)) throw std::invalid_argument("no element " + token);
            const Rect r = e.rect();
            out.push_back({{}, r.x + r.width / 2.0f, true});
            out.push_back({{}, r.y + r.height / 2.0f, true});
        } else {
            out.push_back({token, 0.0f, false});
        }
    }
    return out;
}

static float replay_f(const ReplayToken& token) {
    return token.numeric ? token.value : std::stof(token.text);
}

static int replay_mods(const std::vector<ReplayToken>& p) {
    int mods = 0;
    for (std::size_t i = 2; i < p.size(); ++i) {
        if (p[i].text == "shift") mods |= MOD_SHIFT;
        else if (p[i].text == "ctrl") mods |= MOD_CONTROL;
    }
    return mods;
}

static int replay_key(const std::string& name) {
    static const std::map<std::string, int> keys{
        {"TAB", KEY_TAB}, {"ENTER", KEY_ENTER}, {"ESCAPE", KEY_ESCAPE}, {"SPACE", KEY_SPACE},
        {"UP", KEY_UP}, {"DOWN", KEY_DOWN}, {"LEFT", KEY_LEFT}, {"RIGHT", KEY_RIGHT},
        {"BACKSPACE", KEY_BACKSPACE}, {"DELETE", KEY_DELETE}, {"HOME", KEY_HOME}, {"END", KEY_END},
        {"A", KEY_A}, {"C", KEY_C}, {"V", KEY_V}, {"X", KEY_X}, {"Z", KEY_Z},
    };
    const auto it = keys.find(name);
    return it == keys.end() ? std::stoi(name) : it->second;
}

static int replay_pad(const std::string& name) {
    if (name == "A") return PAD_A;
    if (name == "B") return PAD_B;
    if (name == "X") return PAD_X;
    if (name == "Y") return PAD_Y;
    if (name == "LB") return PAD_LEFT_BUMPER;
    if (name == "RB") return PAD_RIGHT_BUMPER;
    if (name == "DPAD_UP") return PAD_DPAD_UP;
    if (name == "DPAD_DOWN") return PAD_DPAD_DOWN;
    if (name == "DPAD_LEFT") return PAD_DPAD_LEFT;
    if (name == "DPAD_RIGHT") return PAD_DPAD_RIGHT;
    throw std::invalid_argument(name);
}

static void replay_frame(Ui& ui) {
    ui.update();
    ui.sync();
    ui.update();
}

static std::string replay_deepest_hover(Ui& ui) {
    std::string deepest = "-";
    int depth = -1;
    for (const Element& e : ui.elements()) {
        if (e.has_state("hover")) {
            int d = 0;
            for (Element a = e; !is_null(a); a = a.parent()) ++d;
            if (d > depth) {
                depth = d;
                deepest = e.key();
            }
        }
    }
    return deepest;
}

static bool replay_step(const std::string& line, const std::vector<ReplayToken>& p, Ui& ui) {
    const std::string& command = p[0].text;
    if (command == "move") return ui.pointer_move(replay_f(p[1]), replay_f(p[2]));
    if (command == "down" || command == "up") {
        const bool down = command == "down";
        return down ? ui.pointer_down(replay_f(p[1]), replay_f(p[2]), PRIMARY, 0)
                    : ui.pointer_up(replay_f(p[1]), replay_f(p[2]), PRIMARY, 0);
    }
    if (command == "wheel") return ui.wheel(replay_f(p[1]), replay_f(p[2]), 0.0f, replay_f(p[3]), 0);
    if (command == "leave") {
        ui.pointer_leave();
        return false;
    }
    if (command == "key") {
        const int mods = replay_mods(p);
        const int k = replay_key(p[1].text);
        const bool a = ui.key_down(k, mods, false);
        const bool b = ui.key_up(k, mods);
        return a || b;
    }
    if (command == "hold") return ui.key_down(replay_key(p[1].text), replay_mods(p), false);
    if (command == "repeat") return ui.key_down(replay_key(p[1].text), replay_mods(p), true);
    if (command == "release") return ui.key_up(replay_key(p[1].text), replay_mods(p));
    if (command == "text") return ui.type(line.substr(5));
    if (command == "pad") return ui.gamepad(replay_pad(p[1].text), p[2].text == "down");
    if (command == "tick") {
        ui.tick(std::stod(p[1].text));
        return false;
    }
    if (command == "focus-lost") {
        ui.window_focus_lost();
        return false;
    }
    if (command == "screen-closed") {
        ui.screen_closed();
        return false;
    }
    throw std::invalid_argument("unknown replay step: " + line);
}

static Strings replay_run(const std::string& script) {
    Strings events;
    Ui ui = laid(settings_screen(), fixed_text(), 640, 360, 1.25f);
    for (const char* type : {"CLICK", "FOCUS_IN", "CHANGE", "COMMIT", "SUBMIT", "CANCEL", "NAVIGATE", "DISMISS",
                             "DRAG_DROP", "DRAG_END"}) {
        ui.root().on(type, [&, type](Event& e) {
            events.push_back(std::string(type) + ":" + (is_null(e.target) ? "-" : e.target.key()));
        }, TRICKLE_DOWN);
    }
    replay_wire(ui);
    replay_frame(ui);
    Strings trace;
    std::istringstream input(script);
    std::string raw;
    while (std::getline(input, raw)) {
        const std::string line = replay_strip(raw);
        if (line.empty() || line.front() == '#') continue;
        events.clear();
        const std::vector<ReplayToken> resolved = replay_resolve(line, ui);
        const bool consumed = replay_step(line, resolved, ui);
        replay_frame(ui);
        const Element f = ui.focused();
        const std::string focus = is_null(f) ? "-" : f.key();
        const std::string focus_visible = ui.focus_visible() ? "*" : "";
        const std::string was_consumed = consumed ? "true" : "false";
        trace.push_back(replay_pad_text(line, 22) + " " + replay_pad_text(was_consumed, 5) +
            " focus=" + focus + focus_visible + " hover=" + replay_deepest_hover(ui) + " " + replay_event_list(events));
    }
    return trace;
}

CASE(the_game_host_produces_the_golden_trace) {
    const std::string script = resource("ui/input/replay/settings.replay");
    const Strings game = replay_run(script);
    const Strings expected = replay_lines(resource("ui/input/replay/settings.trace"));
    CHECK_EQ(expected.size(), game.size());
    const std::size_t common = std::min(expected.size(), game.size());
    for (std::size_t i = 0; i < common; ++i) {
        CHECK_EQ(expected[i], game[i], "behaviour changed; inspect and regenerate if intended");
    }
}
