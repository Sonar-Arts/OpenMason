// Hit routing, hover enter/leave, click, capture, wheel and scrollbars over real geometry (#288).
// #298: container screens show a slot's tooltip at once (a per-view {@link InputSettings} the host
// sets) and never while a stack rides the cursor (a displayed {@code -sb-anchor: pointer} element),
// as the legacy screens hid it while an item was held.
// Drag and drop negotiation and every cancellation path (#288): no lost items, exactly one
// {@code DRAG_END}, never a drop after a cancel.
#include "ui_doc_rig.hpp"

using namespace doc_rig;

static Doc two_buttons() {
    return screen("t:ui/pointer", box("root").style("width", 400).style("height", 300).style("picking-mode", "ignore")
        .kids(box("panel").style("width", 200).style("height", 120).style("padding-left", 10).kids(
            node("a", "Button").style("width", 80).style("height", 40),
            node("b", "Button").style("width", 80).style("height", 40))));
}

static Doc carried_slots() {
    return screen("t:ui/slots", box("root").style("width", 400).style("height", 300).kids(
        node("slot", "Box").style("width", 40).style("height", 40).prop("tooltip", "Sand"),
        node("carried", "Box").style("position", "absolute").style("-sb-anchor", "pointer")
            .style("width", 36).style("height", 36).style("picking-mode", "ignore").style("display", "none")));
}

static std::string hit(InputRig& r, float x, float y) {
    const Element e = r.ui.hit_test(x, y);
    if (!e) return {};
    return e.key();
}

CASE(enter_and_leave_follow_the_chain_without_refiring_parents) {
    InputRig r(two_buttons());
    for (const char* k : {"panel", "a", "b"}) {
        r.listen(k, BUBBLE_UP, list("POINTER_ENTER", "POINTER_LEAVE"));
    }
    r.ui.pointer_move(r.cx("a"), r.cy("a"));
    CHECK_EQ(list("POINTER_ENTER@panel/AT_TARGET", "POINTER_ENTER@a/AT_TARGET"), r.log);
    r.log.clear();
    r.ui.pointer_move(r.cx("b"), r.cy("b"));
    CHECK_EQ(list("POINTER_LEAVE@a/AT_TARGET", "POINTER_ENTER@b/AT_TARGET"), r.log,
             "moving between siblings never leaves the shared parent");
    r.log.clear();
    r.ui.pointer_leave();
    CHECK_EQ(list("POINTER_LEAVE@b/AT_TARGET", "POINTER_LEAVE@panel/AT_TARGET"), r.log,
             "leave runs deepest first, enter outermost first");
    CHECK(!r.el("b").has_state("hover"));
}

CASE(consumption_follows_the_hit_test) {
    InputRig r(two_buttons());
    CHECK(r.ui.pointer_down(r.cx("a"), r.cy("a"), PRIMARY, 0));
    CHECK(r.ui.pointer_up(r.cx("a"), r.cy("a"), PRIMARY, 0));
    CHECK(!r.ui.pointer_down(350, 250, PRIMARY, 0),
          "the full-screen root ignores picking: a press there belongs to the world");
    CHECK(!r.ui.pointer_up(350, 250, PRIMARY, 0));
    CHECK(r.ui.pointer_down(r.cx("a"), r.cy("a"), PRIMARY, 0));
    CHECK(r.ui.pointer_up(350, 250, PRIMARY, 0), "a release ending a UI press is the UI's");
    CHECK(!r.ui.last_click(), "pressed on a, released elsewhere: no click");
}

CASE(disabled_elements_block_but_receive_nothing) {
    InputRig r(two_buttons());
    r.el("a").set_enabled(false);
    r.frame();
    r.listen("a", BUBBLE_UP, list("POINTER_DOWN", "CLICK", "POINTER_ENTER"));
    r.listen("panel", BUBBLE_UP, list("POINTER_DOWN", "CLICK"));
    r.ui.pointer_move(r.cx("a"), r.cy("a"));
    CHECK(r.click("a"), "consumed: nothing below a disabled button is reached");
    CHECK_EQ(Strings{}, r.log);
    CHECK_NULL(r.ui.last_click());
    CHECK(!r.ui.focused(), "disabled elements are never focused");
}

CASE(hidden_collapsed_and_ignored_elements_let_input_through) {
    Doc doc = screen("t:ui/pass", box("root").style("width", 300).style("height", 200).kids(
        node("under", "Button").style("position", "absolute").style("width", 100).style("height", 50),
        box("ghost").style("position", "absolute").style("width", 100).style("height", 50)
            .style("visibility", "hidden"),
        box("glass").style("position", "absolute").style("width", 100).style("height", 50)
            .style("picking-mode", "ignore")));
    InputRig r(doc);
    r.ui.pointer_down(50, 25, PRIMARY, 0);
    r.ui.pointer_up(50, 25, PRIMARY, 0);
    CHECK_EQ("under", r.ui.last_click().key(), "hidden and ignore-picking elements pass hits through");
    r.el("under").set_style("display", "none");
    r.frame();
    r.ui.pointer_down(50, 25, PRIMARY, 0);
    r.ui.pointer_up(50, 25, PRIMARY, 0);
    CHECK_EQ("root", r.ui.last_click().key(), "collapsed elements receive nothing");
}

CASE(clipped_and_scrolled_content_is_hit_where_it_is_painted) {
    Doc doc = screen("t:ui/scroll", box("root").style("width", 300).style("height", 300).kids(
        node("view", "ScrollView").style("width", 200).style("height", 100).kids(
            node("i0", "Button").style("height", 60).style("flex-shrink", 0),
            node("i1", "Button").style("height", 60).style("flex-shrink", 0),
            node("i2", "Button").style("height", 60).style("flex-shrink", 0)),
        node("below", "Button").style("width", 200).style("height", 50)));
    doc = doc.with_features(list("ui-scroll"));
    InputRig r(doc);
    float x = 100;
    float clipped_y = 130;  // i2 lies at y=120..180 in layout, outside the 100 px view
    CHECK_EQ("below", hit(r, x, clipped_y), "content clipped by the view is not hit");
    r.el("view").scroll_to(0, 60);
    r.frame();
    CHECK_EQ("i1", hit(r, x, 10), "after scrolling, i1 is under the view's top edge");
    CHECK_EQ("i2", hit(r, x, 70));
    Strings got;
    r.el("i2").on("CLICK", [&](Event& e) { got.push_back(e.current.key()); });
    r.ui.pointer_down(x, 70, PRIMARY, 0);
    r.ui.pointer_up(x, 70, PRIMARY, 0);
    CHECK_EQ(list("i2"), got);
}

CASE(wheel_scrolls_the_innermost_container_that_can_still_move) {
    Doc doc = screen("t:ui/wheel", box("root").style("width", 300).style("height", 300).kids(
        node("outer", "ScrollView").style("width", 200).style("height", 150).kids(
            node("inner", "ScrollView").style("height", 100).style("flex-shrink", 0).kids(
                box("content").style("height", 160).style("flex-shrink", 0)),
            box("tail").style("height", 200).style("flex-shrink", 0))));
    doc = doc.with_features(list("ui-scroll"));
    InputSettings step20{.wheel_step = 20};
    InputRig r(doc, 300, 300, step20);
    Element inner = r.el("inner");
    Element outer = r.el("outer");
    CHECK(r.ui.wheel(50, 50, 0, -1, 0));
    r.frame();
    CHECK_NEAR(20, inner.scroll_y(), 0.01);
    CHECK_NEAR(0, outer.scroll_y(), 0.01, "the inner view takes the wheel first");
    for (int i = 0; i < 5; i++) {
        r.ui.wheel(50, 50, 0, -1, 0);
        r.frame();
    }
    CHECK_NEAR(60, inner.scroll_y(), 0.01, "clamped at its extent");
    CHECK(outer.scroll_y() > 0, "once the inner view is at its end the outer one scrolls");
}

CASE(a_handler_can_prevent_wheel_scrolling) {
    Doc doc = screen("t:ui/wheel2", box("root").style("width", 300).style("height", 300).kids(
        node("view", "ScrollView").style("width", 200).style("height", 100).kids(
            box("content").style("height", 300).style("flex-shrink", 0))));
    doc = doc.with_features(list("ui-scroll"));
    InputRig r(doc);
    r.el("view").on("WHEEL", [&](Event& e) { e.prevent(); });
    CHECK(r.ui.wheel(50, 50, 0, -1, 0));
    r.frame();
    CHECK_NEAR(0, r.el("view").scroll_y(), 0.01);
}

CASE(scrollbar_thumb_drags_the_view) {
    Doc doc = screen("t:ui/bar", box("root").style("width", 300).style("height", 300).kids(
        node("view", "ScrollView").style("width", 200).style("height", 100).kids(
            box("content").style("height", 300).style("flex-shrink", 0))));
    doc = doc.with_features(list("ui-scroll"));
    InputRig r(doc);
    Element view = r.el("view");
    float bar_x = view.rect().right() - 2;
    CHECK(r.ui.pointer_down(bar_x, 5, PRIMARY, 0));
    CHECK_EQ(view, r.ui.pointer_capture(), "the bar captures the pointer");
    r.ui.pointer_move(bar_x + 100, 80);  // leaving the bar sideways keeps dragging
    r.frame();
    CHECK(view.scroll_y() > 150, "dragging the thumb down scrolls down, got " + show(view.scroll_y()));
    r.ui.pointer_up(bar_x + 100, 80, PRIMARY, 0);
    CHECK_NULL(r.ui.pointer_capture());
}

CASE(capture_sends_every_move_to_the_capturer) {
    InputRig r(two_buttons());
    Strings moves;
    r.el("a").on("POINTER_MOVE", [&](Event& e) { moves.push_back(e.target.key()); });
    r.el("a").on("POINTER_DOWN", [&](Event&) { r.ui.capture_pointer(r.el("a")); });
    r.ui.pointer_down(r.cx("a"), r.cy("a"), PRIMARY, 0);
    CHECK(r.ui.pointer_move(r.cx("b"), r.cy("b")));
    CHECK(r.ui.pointer_move(-50, -50), "outside the canvas a capture still receives moves");
    CHECK_EQ(list("a", "a"), moves);
    r.ui.pointer_up(r.cx("b"), r.cy("b"), PRIMARY, 0);
    CHECK(!r.ui.pointer_capture(), "the primary release ends a capture");
}

CASE(input_outside_the_canvas_is_not_the_documents) {
    InputRig r(two_buttons());
    CHECK(!r.ui.pointer_down(-1, 10, PRIMARY, 0));
    CHECK(!r.ui.pointer_down(400, 10, PRIMARY, 0), "the right edge is outside");
    CHECK(!r.ui.wheel(10, 300, 0, 1, 0));
    r.ui.pointer_move(r.cx("a"), r.cy("a"));
    r.ui.pointer_move(500, 500);
    CHECK(!r.el("a").has_state("hover"), "leaving the canvas clears hover");
}

CASE(double_clicks_count_within_time_and_distance) {
    InputRig r(two_buttons());
    std::vector<int> counts;
    r.el("a").on("CLICK", [&](Event& e) { counts.push_back(e.clicks); });
    r.click("a");
    r.ui.tick(0.2);
    r.click("a");
    r.ui.tick(1.0);
    r.click("a");
    CHECK(counts == (std::vector<int>{1, 2, 1}));
}

CASE(local_coordinates_invert_scroll_and_translation) {
    Doc doc = screen("t:ui/local", box("root").style("width", 300).style("height", 300).kids(
        node("view", "ScrollView").style("width", 200).style("height", 100).style("left", 10).style("top", 20)
            .style("position", "absolute").kids(
                box("pad").style("height", 50).style("flex-shrink", 0),
                node("target", "Button").style("height", 100).style("flex-shrink", 0)
                    .style("translate-x", 5))));
    doc = doc.with_features(list("ui-scroll"));
    InputRig r(doc);
    r.el("view").scroll_to(0, 30);
    r.frame();
    Rect t = r.el("target").rect();
    CHECK_NEAR(10 + 5, t.x, 0.01);
    CHECK_NEAR(20 + 50 - 30, t.y, 0.01);
    float local[2] = {};
    r.el("target").on("POINTER_DOWN", [&](Event& e) {
        local[0] = e.local_x;
        local[1] = e.local_y;
    });
    r.ui.pointer_down(t.x + 7, t.y + 9, PRIMARY, 0);
    CHECK_NEAR(7, local[0], 0.01);
    CHECK_NEAR(9, local[1], 0.01);
}

CASE(a_view_can_show_tooltips_at_once) {
    InputRig r(carried_slots());
    r.ui.input_settings({.tooltip_delay = 0});
    r.ui.pointer_move(r.cx("slot"), r.cy("slot"));
    r.ui.tick(0);
    CHECK_EQ("Sand", r.ui.tooltip()->text, "no hover delay");
}

CASE(no_hover_tooltip_while_something_rides_the_cursor) {
    InputRig r(carried_slots(), 400, 300, {.tooltip_delay = 0});
    float x = r.cx("slot");
    float y = r.cy("slot");
    r.ui.set_pointer(x, y);
    r.ui.pointer_move(x, y);
    r.frame();
    r.ui.tick(0);
    CHECK(!r.ui.pointer_ghost_shown());
    CHECK_EQ("Sand", r.ui.tooltip()->text);
    r.el("carried").set_style("display", "flex");  // a stack was picked up
    r.frame();
    CHECK(r.ui.pointer_ghost_shown());
    r.ui.tick(0.1);
    CHECK(!r.ui.tooltip(), "hidden while carrying");
    r.el("carried").set_style("display", "none");  // placed
    r.frame();
    r.ui.tick(0.1);
    CHECK_EQ("Sand", r.ui.tooltip()->text, "back once the cursor is empty");
}

CASE(a_ghost_outside_the_frame_hides_nothing) {
    InputRig r(carried_slots());
    r.el("carried").set_style("display", "flex");
    r.frame();
    CHECK(!r.ui.pointer_ghost_shown(), "the cursor layer paints only while the pointer is over the frame");
}

namespace {

// Two slots holding item counts: the "inventory" a drag must never lose items from.
struct Slots {
    std::map<std::string, int> counts;
    Strings ends;
    std::vector<Drag> sessions;
    int drops = 0;

    int total() const {
        int sum = 0;
        for (const auto& entry : counts) sum += entry.second;
        return sum;
    }
};

static Doc drag_slots() {
    return screen("t:ui/drag", box("root").style("width", 400).style("height", 300).style("flex-direction", "row")
        .kids(node("from", "Box").prop("draggable", true).style("width", 50).style("height", 50),
            box("gap").style("width", 100),
            node("to", "Box").style("width", 50).style("height", 50)));
}

static void record_end(Event& e, Slots& s) {
    s.ends.push_back(e.drag.outcome() + ":" + e.drag.cancel_reason());
}

// Wires the slots: "from" offers its stack, "to" accepts and moves it on drop.
static void wire(InputRig& r, Slots& s) {
    s.counts["from"] = 5;
    s.counts["to"] = 0;
    r.el("from").on("DRAG_START", [&](Event& e) { e.set_payload("from"); });
    r.el("to").on("DRAG_OVER", [&](Event& e) { e.accept_drop(); });
    r.el("to").on("DRAG_DROP", [&](Event& e) {
        s.sessions.push_back(e.drag);
        s.drops++;
        const std::string from = text(e.payload);
        s.counts["to"] += s.counts.at(from);
        s.counts[from] = 0;
    });
    r.el("from").on("DRAG_END", [&](Event& e) { record_end(e, s); });
    r.el("root").on("DRAG_END", [&](Event& e) {
        if (e.target == r.el("root")) record_end(e, s);
    });
}

static void start_over_target(InputRig& r) {
    r.ui.pointer_down(r.cx("from"), r.cy("from"), PRIMARY, 0);
    r.ui.pointer_move(r.cx("from") + 20, r.cy("from"));
    r.ui.pointer_move(r.cx("to"), r.cy("to"));
}

CASE(a_drop_moves_the_stack_once) {
    Slots s;
    InputRig r(drag_slots());
    wire(r, s);
    start_over_target(r);
    Drag session = r.ui.drag();
    CHECK(session.is_live());
    CHECK_EQ(r.el("to"), session.acceptor());
    CHECK(r.ui.pointer_up(r.cx("to"), r.cy("to"), PRIMARY, 0));
    CHECK(s.counts == (std::map<std::string, int>{{"from", 0}, {"to", 5}}));
    CHECK_EQ(list("DROPPED:null"), s.ends);
    CHECK(!session.is_live());
    CHECK_EQ(r.el("to"), session.drop_target());
    CHECK(!r.ui.drag());
    CHECK(!r.ui.last_click(), "a drag is not a click");
}

CASE(a_small_wiggle_is_still_a_click) {
    Slots s;
    InputRig r(drag_slots());
    wire(r, s);
    r.ui.pointer_down(r.cx("from"), r.cy("from"), PRIMARY, 0);
    r.ui.pointer_move(r.cx("from") + 3, r.cy("from"));
    r.ui.pointer_up(r.cx("from") + 3, r.cy("from"), PRIMARY, 0);
    CHECK(!r.ui.drag());
    CHECK_EQ(r.el("from"), r.ui.last_click());
    CHECK(s.ends.empty());
}

CASE(dropping_where_nothing_accepts_returns_the_item) {
    Slots s;
    InputRig r(drag_slots());
    wire(r, s);
    r.ui.pointer_down(r.cx("from"), r.cy("from"), PRIMARY, 0);
    r.ui.pointer_move(r.cx("gap"), r.cy("gap"));
    r.ui.pointer_up(r.cx("gap"), r.cy("gap"), PRIMARY, 0);
    CHECK_EQ(5, s.counts.at("from"));
    CHECK_EQ(list("CANCELLED:REJECTED"), s.ends);
}

CASE(a_target_can_reject_in_its_drop_handler) {
    Slots s;
    InputRig r(drag_slots());
    wire(r, s);
    r.el("to").on("DRAG_DROP", [&](Event& e) { e.prevent(); }, TRICKLE_DOWN);
    r.el("to").on("DRAG_DROP", [&](Event& e) { e.stop_now(); }, TRICKLE_DOWN);
    start_over_target(r);
    r.ui.pointer_up(r.cx("to"), r.cy("to"), PRIMARY, 0);
    CHECK_EQ(5, s.counts.at("from"));
    CHECK_EQ(list("CANCELLED:REJECTED"), s.ends);
}

// Every cancellation: same guarantees.
CASE(every_cancellation_ends_once_without_a_stale_drop) {
    std::vector<std::pair<std::string, std::function<void(InputRig&)>>> causes{
        {"ESCAPE", [](InputRig& r) { r.ui.key_down(KEY_ESCAPE, 0, false); }},
        {"TARGET_REMOVED", [](InputRig& r) {
            r.el("to").remove();
            r.frame();
        }},
        {"SOURCE_REMOVED", [](InputRig& r) {
            r.el("from").set_style("display", "none");
            r.frame();
        }},
        {"DISCONNECT", [](InputRig& r) { r.ui.cancel_interactions("DISCONNECT"); }},
        {"WINDOW_FOCUS_LOST", [](InputRig& r) { r.ui.window_focus_lost(); }},
        {"SCREEN_CLOSED", [](InputRig& r) { r.ui.screen_closed(); }},
    };
    for (const auto& entry : causes) {
        Slots s;
        InputRig r(drag_slots());
        wire(r, s);
        start_over_target(r);
        Drag session = r.ui.drag();
        entry.second(r);
        const std::string why = entry.first;
        CHECK(!session.is_live(), why);
        CHECK_EQ(entry.first, session.cancel_reason(), why);
        CHECK_EQ(1, s.ends.size(), why + ": exactly one DRAG_END " + show(s.ends));
        // The release that follows must not drop anything.
        r.ui.pointer_up(175, 25, PRIMARY, 0);
        CHECK_EQ(0, s.drops, why + ": no drop after a cancel");
        CHECK_EQ(5, s.total(), why + ": no item lost");
        CHECK_EQ(1, s.ends.size(), why);
    }
}

CASE(escape_during_a_drag_is_consumed_and_does_not_reach_the_host) {
    Slots s;
    InputRig r(drag_slots());
    wire(r, s);
    start_over_target(r);
    CHECK(r.ui.key_down(KEY_ESCAPE, 0, false));
    CHECK(r.ui.key_up(KEY_ESCAPE, 0));
}

CASE(enter_and_leave_track_the_dragged_payload) {
    Slots s;
    InputRig r(drag_slots());
    wire(r, s);
    Strings log;
    r.el("to").on("DRAG_ENTER", [&](Event&) { log.push_back("enter"); });
    r.el("to").on("DRAG_LEAVE", [&](Event&) { log.push_back("leave"); });
    start_over_target(r);
    r.ui.pointer_move(r.cx("gap"), r.cy("gap"));
    CHECK(!r.ui.drag().acceptor(), "leaving the target withdraws its acceptance");
    r.ui.pointer_move(r.cx("to"), r.cy("to"));
    r.ui.pointer_up(r.cx("to"), r.cy("to"), PRIMARY, 0);
    CHECK_EQ(list("enter", "leave", "enter", "leave"), log);
}

CASE(code_can_start_a_drag_for_controllers) {
    Slots s;
    InputRig r(drag_slots());
    wire(r, s);
    Element from = r.el("from");
    Drag session = r.ui.start_drag(from, "from", "PROGRAM");
    CHECK(session.is_live());
    CHECK(r.ui.gamepad(PAD_B, true), "B cancels the drag");
    CHECK_EQ(list("CANCELLED:ESCAPE"), s.ends);
    CHECK(session.id > 0);
    Drag next = r.ui.start_drag(from, "from", "PROGRAM");
    CHECK(next.id > session.id, "ids are never reused");
}

}  // namespace
