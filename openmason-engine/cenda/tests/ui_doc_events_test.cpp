// Events on their way: down to the target and up again, stopping, preventing, handlers that change the tree.
#include "ui_doc_rig.hpp"

using namespace doc_rig;

static Doc nested() {
    return screen("t:ui/dispatch", box("root").style("width", 300).style("height", 200).kids(
        box("panel").style("width", 200).style("height", 100).kids(node("button", "Button").style("width", 100).style("height", 40))));
}

CASE(trickle_down_then_target_then_bubble_up) {
    InputRig r(nested());
    for (const char* k : {"root", "panel", "button"}) {
        r.listen(k, TRICKLE_DOWN, list("CLICK"));
        r.listen(k, BUBBLE_UP, list("CLICK"));
    }
    r.click("button");
    CHECK_EQ(list("CLICK@root/TRICKLE_DOWN", "CLICK@panel/TRICKLE_DOWN", "CLICK@button/AT_TARGET", "CLICK@button/AT_TARGET", "CLICK@panel/BUBBLE_UP", "CLICK@root/BUBBLE_UP"), r.log);
}

CASE(non_bubbling_events_stop_at_the_target) {
    InputRig r(nested());
    r.listen("root", TRICKLE_DOWN, list("FOCUS"));
    r.listen("root", BUBBLE_UP, list("FOCUS", "FOCUS_IN"));
    r.listen("button", BUBBLE_UP, list("FOCUS"));
    r.click("button");
    CHECK_EQ(list("FOCUS_IN@root/BUBBLE_UP", "FOCUS@root/TRICKLE_DOWN", "FOCUS@button/AT_TARGET"), r.log, "FOCUS trickles but does not bubble; FOCUS_IN bubbles");
}

CASE(stop_propagation_finishes_the_current_element_only) {
    InputRig r(nested());
    r.el("panel").on("CLICK", [&](Event& e) {
        r.log.push_back("first");
        e.stop();
    });
    r.el("panel").on("CLICK", [&](Event&) { r.log.push_back("second"); });
    r.el("root").on("CLICK", [&](Event&) { r.log.push_back("root"); });
    r.click("button");
    CHECK_EQ(list("first", "second"), r.log);
}

CASE(stop_immediate_propagation_skips_the_rest_of_the_element_too) {
    InputRig r(nested());
    r.el("panel").on("CLICK", [&](Event& e) {
        r.log.push_back("first");
        e.stop_now();
    });
    r.el("panel").on("CLICK", [&](Event&) { r.log.push_back("second"); });
    r.click("button");
    CHECK_EQ(list("first"), r.log);
}

CASE(trickle_down_can_stop_before_the_target) {
    InputRig r(nested());
    r.el("root").on("CLICK", [](Event& e) { e.stop(); }, TRICKLE_DOWN);
    r.listen("button", BUBBLE_UP, list("CLICK"));
    r.click("button");
    CHECK(r.log.empty(), "a parent's trickle-down handler intercepts first");
}

CASE(a_throwing_handler_is_reported_and_dispatch_continues) {
    InputRig r(nested());
    r.el("button").on("CLICK", [](Event&) { throw std::logic_error("boom"); });
    r.el("root").on("CLICK", [&](Event&) { r.log.push_back("root still runs"); });
    r.click("button");
    CHECK_EQ(list("root still runs"), r.log);
    CHECK(r.ui.has("EVENT_HANDLER_FAILED"));
}

CASE(handlers_added_during_dispatch_apply_to_the_next_event) {
    InputRig r(nested());
    Strings seen;
    const Element button = r.el("button");
    button.on("CLICK", [&](Event&) {
        seen.push_back("outer");
        button.on("CLICK", [&](Event&) { seen.push_back("late"); });
    });
    r.click("button");
    CHECK_EQ(list("outer"), seen);
    r.click("button");
    CHECK_EQ(list("outer", "outer", "late"), seen);
}

CASE(a_handler_removing_an_ancestor_stops_delivery_to_it) {
    InputRig r(nested());
    r.el("button").on("CLICK", [&](Event&) { r.el("panel").remove(); });
    r.listen("panel", BUBBLE_UP, list("CLICK"));
    r.listen("root", BUBBLE_UP, list("CLICK"));
    r.click("button");
    CHECK_EQ(list("CLICK@root/BUBBLE_UP"), r.log, "removed elements on the path are skipped");
}
