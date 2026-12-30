// Additive animation layers, animation lifetime and precedence, and named UI state machines in running documents.
#include "ui_doc_rig.hpp"

#include <cmath>
#include <stdexcept>

using namespace doc_rig;

static const PlayOptions ADD{.add = true};
static const TweenOptions ADD_TWEEN{.add = true};

// --- Additive composition -----------------------------------------------------------------------------------------------

static Ui additive_panel() {
    return run(screen("t:ui/p", box("root").kids(box("panel").style("translate-x", 10).style("opacity", 0.5))));
}

// A one-second shake: +8 at 0.25 s, −8 at 0.75 s, back to 0.
static Clip shake() {
    return clip("shake", 1, "once", track("panel", "style:translate-x",
        key(0, 0), key(0.25, 8), key(0.75, -8), key(1, 0)));
}

CASE(an_additive_tween_stacks_on_the_cascade) {
    Ui ui = additive_panel();
    ui.tween("panel", obj("translate-x", 4), 1, "linear", ADD_TWEEN, nullptr);
    frame(ui, 0.5);
    CHECK_NEAR(12, num(ui, "panel", "translate-x"), 1e-9, "cascade 10 + half of +4");
    CHECK_NEAR(10, number(ui.find("panel").base_style("translate-x")), 1e-9, "the cascade itself is untouched");
}

CASE(a_shake_runs_on_top_of_a_slide_and_neither_interrupts_the_other) {
    Lines slide_log;
    Lines shake_log;
    Ui ui = additive_panel();
    ui.play(clip("slide", 1, "once",
        track("panel", "style:translate-x", key(0, 0), key(1, 100))), {}, &slide_log);
    frame(ui, 0.25);
    ui.play(shake(), ADD, &shake_log);
    frame(ui, 0.25);
    CHECK_NEAR(50 + 8, num(ui, "panel", "translate-x"), 1e-9, "slide at 0.5 + shake at 0.25");
    frame(ui, 0.5);
    CHECK_NEAR(100 - 8, num(ui, "panel", "translate-x"), 1e-9, "slide held at its end + shake at 0.75");
    CHECK_EQ(list("done"), slide_log);
    CHECK(shake_log.empty(), "the shake keeps running");

    // A replacing tween started now starts from the slide's value, not slide + shake.
    ui.tween("panel", obj("translate-x", 0), 1, "linear", {}, nullptr);
    CHECK(shake_log.empty(), "a replacing animation never takes an additive layer");
    frame(ui, 0);
    CHECK_NEAR(100 - 8, num(ui, "panel", "translate-x"), 1e-9, "from 100 under the shake");
    frame(ui, 0.25);
    CHECK_NEAR(75, num(ui, "panel", "translate-x"), 1e-9, "the shake ended at 0 and left nothing");
    CHECK_EQ(list("done"), shake_log);
}

CASE(additive_layers_sum_and_a_finished_zero_delta_leaves_no_channel) {
    Ui ui = additive_panel();
    ui.play(shake(), ADD, nullptr);
    ui.tween("panel", obj("translate-x", 2), 0.25, "linear", ADD_TWEEN, nullptr);
    frame(ui, 0.25);
    CHECK_NEAR(10 + 8 + 2, num(ui, "panel", "translate-x"), 1e-9, "cascade + shake + tween");
    frame(ui, 0.75);
    CHECK_NEAR(12, num(ui, "panel", "translate-x"), 1e-9, "the tween's +2 holds; the shake ended on 0");
    ui.release("panel", "translate-x");
    frame(ui, 0);
    CHECK_NEAR(10, num(ui, "panel", "translate-x"), 1e-9, "release drops additive layers too");
    CHECK_EQ(0, ui.channel_count());
}

CASE(a_held_delta_follows_the_cascade_underneath) {
    Ui ui = additive_panel();
    ui.tween("panel", obj("translate-x", 5), 0, "linear", ADD_TWEEN, nullptr);
    frame(ui, 0);
    CHECK_NEAR(15, num(ui, "panel", "translate-x"), 1e-9);
    ui.find("panel").set_style("translate-x", 40);
    ui.resolve_styles();
    CHECK_NEAR(45, num(ui, "panel", "translate-x"), 1e-9, "same frame: the delta rides the new cascade");
}

CASE(replaying_a_held_shake_never_piles_up_layers) {
    Ui ui = additive_panel();
    const int owner = ui.new_owner();
    const Clip nudge = clip("nudge", 0.1, "once", track("panel", "style:translate-x",
        key(0, 0), key(0.1, 3)));
    for (int i = 0; i < 5; i++) {
        ui.play(nudge, {.add = true, .owner = owner}, nullptr);
        frame(ui, 0.2);
    }
    CHECK_NEAR(13, num(ui, "panel", "translate-x"), 1e-9, "one held +3, not five");
    ui.release_held(owner, 0);
    frame(ui, 0);
    CHECK_NEAR(10, num(ui, "panel", "translate-x"), 1e-9, "the owner's held delta is released");
}

CASE(non_additive_channels_are_refused) {
    Ui ui = run(screen("t:ui/p", box("root").kids(box("panel"))));
    CHECK_THROWS(std::invalid_argument, ui.tween("panel", obj("visibility", "hidden"), 1, "linear", ADD_TWEEN, nullptr));
    ui.play(clip("v", 1, "once",
        track("panel", "style:visibility", key(0, "hidden")),
        track("panel", "style:opacity", key(0, -0.5))), ADD, nullptr);
    frame(ui, 0);
    CHECK(ui.has("ANIMATION_TRACK"), "the visibility track is reported");
    CHECK_NEAR(0.5, num(ui, "panel", "opacity"), 1e-9, "the opacity track still adds (1 − 0.5)");
    CHECK(is_null(ui.find("panel").animated_style("visibility")), "visibility is never animated");
}

CASE(a_removed_element_takes_its_additive_layers_along) {
    Lines log;
    Ui ui = additive_panel();
    ui.play(shake(), ADD, &log);
    frame(ui, 0.1);
    ui.find("panel").remove();
    frame(ui, 0.1);
    CHECK_EQ(list("stopped"), log);
    CHECK_EQ(0, ui.channel_count());
    CHECK_NULL(ui.find("panel"));
}

CASE(an_external_clock_drives_an_additive_layer_deterministically) {
    Ui ui = additive_panel();
    ui.clock_set("battle.sim", 0);
    ui.play(shake(), {.clock = "battle.sim", .add = true}, nullptr);
    ui.clock_set("battle.sim", 0.25);
    frame(ui, 5); // the UI clock's step is irrelevant
    CHECK_NEAR(18, num(ui, "panel", "translate-x"), 1e-9);
    ui.clock_set("battle.sim", 0.5);
    frame(ui, 0);
    CHECK_NEAR(10, num(ui, "panel", "translate-x"), 1e-9, "mid-way between +8 and −8");
}

// --- Animation lifetime and event crossing ------------------------------------------------------------------------------

static Doc animation_list() {
    return screen("t:ui/list", box("root").kids(box("row1").style("opacity", 1), box("row2").style("opacity", 1)));
}

CASE(removing_an_element_releases_its_channels_and_interrupts_what_animated_only_it) {
    Lines log;
    Ui ui = run(animation_list());
    ui.tween("row1", obj("opacity", 0), 0.2, "linear", {}, &log);
    frame(ui, 0.5); // finished: held (fill hold)
    CHECK_EQ(list("done"), log);
    CHECK_EQ(1, ui.channel_count(), "the held fade keeps its channel");

    const double running = ui.tween("row2", obj("opacity", 0), 10, "linear", {}, &log);
    ui.find("row1").remove();
    ui.find("row2").remove();
    CHECK_EQ(0, ui.channel_count(), "removed elements leave no channels behind");
    CHECK(!ui.is_running(running));
    CHECK_EQ(list("done", "stopped"), log, "the running tween was interrupted");

    // The key comes back: it starts clean, and nothing old writes into it.
    Element again = ui.root().insert_child(-1, box("row2").style("opacity", 1));
    frame(ui, 1);
    CHECK_NEAR(1, num(ui, "row2", "opacity"), 1e-9);
    CHECK_NOT_NULL(again.style("opacity"));
}

CASE(a_reload_that_drops_an_element_drops_its_channels) {
    Ui ui = run(animation_list());
    ui.tween("row2", obj("opacity", 0.25), 0.1, "linear", {}, nullptr);
    frame(ui, 1);
    ui.reload(screen("t:ui/list", box("root").kids(box("row1").style("opacity", 1))));
    ui.resolve_styles();
    CHECK_EQ(0, ui.channel_count());
}

CASE(repeated_removal_of_animated_rows_does_not_accumulate_channels) {
    Ui ui = run(screen("t:ui/chat", box("root")));
    for (int i = 0; i < 200; i++) {
        const std::string id = "line" + std::to_string(i);
        ui.root().insert_child(-1, box(id).style("opacity", 1));
        ui.resolve_styles();
        ui.tween(id, obj("opacity", 0), 0.05, "linear", {}, nullptr);
        frame(ui, 0.1);
        if (i >= 5) {
            ui.find("line" + std::to_string(i - 5)).remove();
        }
    }
    CHECK_EQ(5, ui.channel_count(), "only the five lines still shown hold a fade");
}

static Clip slide(const std::string& loop, const std::vector<std::pair<double, std::string>>& events) {
    return with_events(clip("s", 1, loop, track("row1", "style:translate-x", key(0, 0), key(1, 10))), events);
}

CASE(ping_pong_fires_each_event_once_per_pass_in_both_directions) {
    Lines log;
    Ui ui = run(animation_list());
    ui.play(slide("ping-pong", {{0.2, "e"}}), {}, &log);
    for (int i = 0; i < 40; i++) {
        frame(ui, 0.05); // 2 s: forward to 1, back to 0
    }
    CHECK_EQ(list("event:e", "event:e"), log, "0.2 forward and 1.8 (= 0.2 backward)");
    for (int i = 0; i < 40; i++) {
        frame(ui, 0.05);
    }
    CHECK_EQ(4, log.size(), "one firing per pass, never one per frame of the backward half");
}

CASE(ping_pong_endpoints_fire_once_per_turn) {
    Lines log;
    Ui ui = run(animation_list());
    ui.play(slide("ping-pong", {{0.0, "start"}, {1.0, "far"}}), {}, &log);
    for (int i = 0; i < 40; i++) {
        frame(ui, 0.05);
    }
    CHECK_EQ(list("event:start", "event:far", "event:start"), log);
}

CASE(a_frame_step_longer_than_the_clip_fires_every_crossed_event_in_order) {
    Lines log;
    Ui ui = run(animation_list());
    ui.play(slide("loop", {{0.25, "a"}, {0.75, "b"}}), {}, &log);
    frame(ui, 2.5); // crosses 0.25, 0.75, 1.25, 1.75, 2.25
    CHECK_EQ(list("event:a", "event:b", "event:a", "event:b", "event:a"), log);
}

CASE(a_clock_that_goes_backwards_fires_nothing) {
    Lines log;
    Ui ui = run(animation_list());
    ui.clock_set("ext", 5);
    ui.play(slide("loop", {{0.5, "e"}}), {.clock = "ext"}, &log);
    ui.clock_set("ext", 5.9);
    frame(ui, 0);
    CHECK_EQ(list("event:e"), log);
    ui.clock_set("ext", 4);
    frame(ui, 0);
    ui.clock_set("ext", 4.2);
    frame(ui, 0);
    CHECK_EQ(list("event:e"), log);
}

CASE(reduced_motion_loops_hold_their_first_frame_and_stop_firing) {
    Lines log;
    Ui ui = run(animation_list());
    ui.preferences(true, 1);
    ui.play(slide("loop", {{0.0, "start"}, {0.5, "mid"}}), {}, &log);
    frame(ui, 3);
    CHECK_EQ(list("event:start"), log);
}

// --- State machines follow the archive ----------------------------------------------------------------------------------

static Doc glowing(double opacity, bool with_machine) {
    Doc doc = screen("t:ui/glow", box("root").kids(box("lamp").style("opacity", 1)))
        .with_animation(clip("glow", 1, "loop", track("lamp", "style:opacity", key(0, opacity))));
    return with_machine ? doc.with_state_machine(machine("mode", "manual", "", "lit", {state("lit", "glow")})) : doc;
}

CASE(an_edited_state_clip_reaches_a_running_machine_on_reload) {
    Ui ui = run(glowing(0.3, true));
    frame(ui, 0.1);
    CHECK_NEAR(0.3, num(ui, "lamp", "opacity"), 1e-9);
    ui.reload(glowing(0.7, true));
    frame(ui, 0.1);
    CHECK_EQ("lit", ui.machine_state("", "mode"), "the machine keeps its state");
    CHECK_NEAR(0.7, num(ui, "lamp", "opacity"), 1e-9, "and plays the edited clip");
}

CASE(a_removed_machine_hands_what_it_held_back_to_the_cascade) {
    Ui ui = run(glowing(0.3, true));
    frame(ui, 0.1);
    CHECK_NEAR(0.3, num(ui, "lamp", "opacity"), 1e-9);
    ui.reload(glowing(0.3, false));
    frame(ui, 0.1);
    CHECK_NEAR(1, num(ui, "lamp", "opacity"), 1e-9, "no orphaned held value");
    CHECK_EQ(0, ui.channel_count());
}

// --- Per-channel precedence ---------------------------------------------------------------------------------------------

static Ui precedence_panel() {
    return run(screen("t:ui/p", box("root").kids(box("panel").style("opacity", 1))));
}

CASE(a_binding_resumes_its_latest_value_when_the_animation_is_released_or_ends) {
    const Doc doc = declare(
        screen("t:ui/hud", box("root").data("hud").kids(
            box("bar").name("bar").bind("style:opacity", ".alpha", "to-target")),
            sheet("s", rule("#bar", {tr("opacity", 0.2)}, "width", 10))),
        list("ui-data"), list("t:hud@1"));
    Host host;
    Host::Root& hud = host.cell("hud", type_object("alpha", "number"), obj("alpha", 0.8), {.contract = "t:hud"});
    Ui ui(doc);
    host.bind(ui);
    ui.resolve_styles();
    CHECK_NEAR(0.8, num(ui, "bar", "opacity"), 1e-9);

    const double t = ui.tween("bar", obj("opacity", 0), 0.5, "linear", {}, nullptr);
    frame(ui, 0.25);
    CHECK_NEAR(0.4, num(ui, "bar", "opacity"), 1e-9, "the tween owns the channel");
    hud.set(obj("alpha", 0.6));
    frame(ui, 0);
    CHECK_NEAR(0.6, number(ui.find("bar").base_style("opacity"), -1), 1e-9,
        "the binding keeps updating underneath");
    CHECK_NEAR(0.4, num(ui, "bar", "opacity"), 1e-9, "while the animation stays on top");

    frame(ui, 0.25); // ends, holds 0
    CHECK(!ui.is_running(t));
    CHECK_NEAR(0, num(ui, "bar", "opacity"), 1e-9, "a finished tween holds");

    ui.release("bar", "opacity");
    frame(ui, 0.1);
    CHECK_NEAR(0.3, num(ui, "bar", "opacity"), 1e-9, "released through the declared 0.2 s transition");
    frame(ui, 0.15);
    CHECK_NEAR(0.6, num(ui, "bar", "opacity"), 1e-9, "the binding's latest value");
    CHECK(is_null(ui.find("bar").animated_style("opacity")), "the channel is gone");
}

CASE(fill_release_hands_back_when_the_clip_ends) {
    Ui ui = precedence_panel();
    ui.play(clip("f", 0.5, "once", track("panel", "style:opacity", key(0, 0), key(0.5, 0.2))),
        {.fill = "release"}, nullptr);
    frame(ui, 0.25);
    CHECK_NEAR(0.1, num(ui, "panel", "opacity"), 1e-9);
    frame(ui, 0.25);
    CHECK_NEAR(1, num(ui, "panel", "opacity"), 1e-9, "inline 1 again: no transition declared, so at once");
}

CASE(a_newer_animation_takes_over_only_the_channels_it_animates) {
    Lines clip_log;
    Lines tween_log;
    Ui ui = precedence_panel();
    ui.play(clip("c", 1, "once",
        track("panel", "style:opacity", key(0, 0), key(1, 1)),
        track("panel", "style:translate-x", key(0, 0), key(1, 100))), {}, &clip_log);
    frame(ui, 0.5);
    ui.tween("panel", obj("opacity", 0), 0.5, "linear", {}, &tween_log);
    frame(ui, 0.25);
    CHECK_NEAR(0.25, num(ui, "panel", "opacity"), 1e-9, "the tween, from what was shown (0.5)");
    CHECK_NEAR(75, num(ui, "panel", "translate-x"), 1e-9, "the clip keeps its other track");
    CHECK(clip_log.empty(), "partly overridden, not interrupted");

    ui.tween("panel", obj("translate-x", 0), 1, "linear", {}, nullptr);
    CHECK_EQ(list("stopped"), clip_log, "left with no channel: interrupted");
}

CASE(blend_cross_fades_from_what_is_shown) {
    Ui ui = precedence_panel();
    ui.tween("panel", obj("translate-x", 40), 0, "linear", {}, nullptr);
    frame(ui, 0);
    const Clip c = clip("b", 1, "once", track("panel", "style:translate-x", key(0, 0), key(1, 0)));
    ui.play(c, {.blend = 0.4}, nullptr);
    ui.resolve_styles();
    CHECK_NEAR(40, num(ui, "panel", "translate-x"), 1e-9, "no pop on the first frame");
    frame(ui, 0.2);
    CHECK_NEAR(20, num(ui, "panel", "translate-x"), 1e-4, "half way (ease-in-out midpoint)");
    frame(ui, 0.2);
    CHECK_NEAR(0, num(ui, "panel", "translate-x"), 1e-9, "the clip alone after the blend");
}

CASE(stop_modes_hold_jump_or_release) {
    const Clip c = clip("s", 1, "once", track("panel", "style:translate-y", key(0, 0), key(1, 10)));
    for (const std::string& mode : Strings{"hold", "end", "release"}) {
        Lines log;
        Ui ui = precedence_panel();
        const double t = ui.play(c, {}, &log);
        frame(ui, 0.3);
        CHECK(ui.stop(t, mode));
        frame(ui, 0.5);
        const double expected = mode == "hold" ? 3 : mode == "end" ? 10 : NAN;
        CHECK_NEAR(expected, num(ui, "panel", "translate-y"), 1e-6, show(mode));
        CHECK_EQ(list("stopped"), log);
        CHECK(!ui.stop(t, mode), "already ended");
    }
}

CASE(retrigger_restarts_unless_asked_to_keep_the_running_playback) {
    const Clip c = clip("r", 1, "once", track("panel", "style:translate-x", key(0, 0), key(1, 10)));
    Lines first;
    Ui ui = precedence_panel();
    const int owner = ui.new_owner();
    const double a = ui.play(c, {.owner = owner}, &first);
    frame(ui, 0.5);
    const double kept = ui.play(c, {.restart = false, .owner = owner}, nullptr);
    CHECK_EQ(a, kept, "restart = false returns the running playback");
    const double b = ui.play(c, {.owner = owner}, nullptr);
    ui.resolve_styles();
    CHECK(b != a);
    CHECK_EQ(list("stopped"), first, "the retriggered playback interrupts the old one");
    CHECK_NEAR(0, num(ui, "panel", "translate-x"), 1e-9, "from the start again");
}

CASE(transitions_keep_tracking_the_cascade_under_a_held_value) {
    Ui ui = run(screen("t:ui/h", box("root").kids(box("panel").name("panel").style("opacity", 1)),
        sheet("s", rule("#panel.dim", {tr("opacity", 0.4)}, "opacity", 0.2))));
    ui.tween("panel", obj("opacity", 0.9), 0, "linear", {}, nullptr);
    frame(ui, 0);
    ui.find("panel").add_class("dim"); // matches the rule that declares the transition
    ui.find("panel").set_style("opacity", 0.5); // the local write wins the value: 1 → 0.5
    ui.resolve_styles(); // the transition starts now (t = 0)
    frame(ui, 0.1);
    CHECK_NEAR(0.9, num(ui, "panel", "opacity"), 1e-9, "the held explicit value stays on top");
    ui.release("panel", "opacity");
    frame(ui, 0);
    CHECK_NEAR(0.875, num(ui, "panel", "opacity"), 1e-9, "the transition ran underneath: 0.1 of 0.4 s");
    frame(ui, 0.3);
    CHECK_NEAR(0.5, num(ui, "panel", "opacity"), 1e-9);
}

CASE(clearing_an_owner_leaves_others_running) {
    Lines a;
    Lines b;
    Ui ui = precedence_panel();
    const int script = ui.new_owner();
    const int machine_owner = ui.new_owner();
    ui.tween("panel", obj("translate-x", 10), 1, "linear", {.owner = script}, &a);
    ui.tween("panel", obj("translate-y", 10), 1, "linear", {.owner = machine_owner}, &b);
    frame(ui, 0.5);
    ui.clear_animations(script);
    frame(ui, 0.5);
    CHECK_NEAR(5, num(ui, "panel", "translate-x"), 1e-9, "cleared: frozen where it was, never notified");
    CHECK_NEAR(10, num(ui, "panel", "translate-y"), 1e-9);
    CHECK(a.empty());
    CHECK_EQ(list("done"), b);
}

CASE(prop_tracks_animate_widget_properties_without_writing_the_source) {
    Ui ui = run(screen("t:ui/l", box("root").kids(label("title", "Hello"))));
    ui.tween("title", obj("prop:text", "Bye"), 0.5, "linear", {}, nullptr);
    frame(ui, 0.25);
    CHECK_EQ("Hello", ui.find("title").text("text"), "discrete: switches at the end");
    frame(ui, 0.25);
    CHECK_EQ("Bye", ui.find("title").text("text"));
    CHECK(is_null(ui.find("title").local_prop("text")), "the local (script) layer is untouched");
    ui.release("title", "prop:text");
    CHECK_EQ("Hello", ui.find("title").text("text"));
}

// --- Named UI state machines --------------------------------------------------------------------------------------------

static const std::string BUTTON = "t:ui/fancy_button";

// A component whose frame grows on hover, shrinks when pressed and fades when disabled.
static Doc fancy_button() {
    const Machine m = machine("look", "interaction", "frame", "normal", {
        state("normal"), state("hover", "hovered"), state("pressed", "pressed"), state("disabled", "off")}, {
        change("normal", "hover", "hover_in", 0, "")});
    return component(BUTTON, node("frame", "Button"), contract({}))
        .with_animation(clip("hover_in", 0.2, "once",
            track("frame", "style:scale", key(0, 1), key(0.2, 1.1))))
        .with_animation(clip("hovered", 1, "loop",
            track("frame", "style:scale", key(0, 1.1), key(1, 1.1))))
        .with_animation(clip("pressed", 0.1, "once", track("frame", "style:scale", key(0, 0.95))))
        .with_animation(clip("off", 0.1, "once", track("frame", "style:opacity", key(0, 0.5))))
        .with_state_machine(m);
}

static Context with_button() {
    return Context().with_component(fancy_button());
}

static Ui two_buttons() {
    Ui ui(screen("t:ui/menu", box("root").kids(
        inst("a", BUTTON, obj()), inst("b", BUTTON, obj()))), with_button());
    frame(ui, 0);
    return ui;
}

CASE(interaction_machines_follow_pseudo_states_per_component_instance) {
    Ui ui = two_buttons();
    CHECK_EQ("normal", ui.machine_state("a", "look"));
    Element a = ui.find("a/frame");
    a.set_state("hover", true);
    frame(ui, 0.1);
    CHECK_EQ("hover", ui.machine_state("a", "look"));
    CHECK_EQ("normal", ui.machine_state("b", "look"), "instances are independent");
    frame(ui, 0.1);
    CHECK_NEAR(1.05, num(ui, "a/frame", "scale"), 1e-6, "the transition clip started at the frame's poll");
    frame(ui, 0.1);
    CHECK_NEAR(1.1, num(ui, "a/frame", "scale"), 1e-6, "transition clip, then the state's loop");
    CHECK(std::isnan(num(ui, "b/frame", "scale")));

    a.set_state("active", true);
    frame(ui, 0.05);
    CHECK_EQ("pressed", ui.machine_state("a", "look"), "pressed outranks hover");
    CHECK_NEAR(0.95, num(ui, "a/frame", "scale"), 1e-6);
    a.set_enabled(false);
    frame(ui, 0.05);
    CHECK_EQ("disabled", ui.machine_state("a", "look"), "disabled outranks everything");
    CHECK_NEAR(0.5, num(ui, "a/frame", "opacity"), 1e-6);
    CHECK(std::isnan(num(ui, "a/frame", "scale")), "what the new clip does not pose goes back");

    a.set_enabled(true);
    a.set_state("active", false);
    a.set_state("hover", false);
    frame(ui, 0.05);
    CHECK_EQ("normal", ui.machine_state("a", "look"));
    CHECK(std::isnan(num(ui, "a/frame", "opacity")), "normal has no clip: the cascade again");
}

// A screen with a manual open/closed machine and a reduced-motion alternate.
static Doc menu_screen() {
    const Machine m = machine("screen", "manual", "", "closed", {
        state("closed", "closed_pose"), state("open")}, {
        change("*", "open", "open_in", 0, "open_fade"),
        change("open", "closed", "", 0.2, "")});
    return screen("t:ui/menu2", box("root").kids(box("panel")))
        .with_animation(clip("closed_pose", 0.1, "once",
            track("panel", "style:opacity", key(0, 0)), track("panel", "style:translate-y", key(0, 40))))
        .with_animation(clip("open_in", 0.4, "once",
            track("panel", "style:opacity", key(0, 0), key(0.4, 1)),
            track("panel", "style:translate-y", key(0, 40), key(0.4, 0))))
        .with_animation(clip("open_fade", 0.1, "once",
            track("panel", "style:opacity", key(0, 0), key(0.1, 1))))
        .with_state_machine(m);
}

CASE(manual_machines_play_their_transition_then_their_state_and_report_arrival) {
    Lines log;
    Ui ui(menu_screen());
    frame(ui, 0);
    CHECK_EQ("closed", ui.machine_state("", "screen"));
    CHECK_NEAR(0, num(ui, "panel", "opacity"), 1e-9, "the initial state's clip poses at once");
    const double t = ui.machine_set("", "screen", "open", &log);
    CHECK(t != 0.0);
    frame(ui, 0.2);
    CHECK_NEAR(0.5, num(ui, "panel", "opacity"), 1e-6);
    CHECK_NEAR(20, num(ui, "panel", "translate-y"), 1e-6);
    frame(ui, 0.2);
    CHECK_EQ(list("done"), log, "arrived");
    frame(ui, 0);
    CHECK(std::isnan(num(ui, "panel", "opacity")), "'open' has no clip: back to the cascade");

    CHECK_EQ(0, ui.machine_set("", "screen", "open", nullptr), "already there");
    CHECK_THROWS(std::invalid_argument, ui.machine_set("", "screen", "ajar", nullptr));
    CHECK_THROWS(std::invalid_argument, ui.machine_set("", "nope", "open", nullptr));

    ui.machine_set("", "screen", "closed", nullptr); // blend 0.2 into the closed pose
    frame(ui, 0.1);
    const double mid = num(ui, "panel", "translate-y");
    CHECK(mid > 0 && mid < 40, "cross-fading into the pose: " + show(mid));
}

CASE(reduced_motion_takes_the_declared_alternate_and_never_slides) {
    Lines log;
    Ui ui(menu_screen());
    ui.preferences(true, 1);
    frame(ui, 0);
    ui.machine_set("", "screen", "open", &log);
    frame(ui, 0);
    CHECK_EQ(list("done"), log, "the fade alternate ends at once under reduced motion");
    CHECK(std::isnan(num(ui, "panel", "translate-y")), "no slide ever shows");
    CHECK_EQ("open", ui.machine_state("", "screen"));
}

CASE(reduced_motion_keeps_the_pose_of_a_one_shot_state) {
    Ui ui = two_buttons();
    ui.preferences(true, 1);
    frame(ui, 0);
    ui.find("a/frame").set_state("hover", true);
    ui.find("a/frame").set_state("active", true);
    frame(ui, 0);
    CHECK_EQ("pressed", ui.machine_state("a", "look"));
    CHECK_NEAR(0.95, num(ui, "a/frame", "scale"), 1e-6, "the clip ends at once, its pose stays");
    frame(ui, 1);
    CHECK_NEAR(0.95, num(ui, "a/frame", "scale"), 1e-6);
    ui.find("a/frame").set_state("active", false);
    ui.find("a/frame").set_state("hover", false);
    frame(ui, 0);
    CHECK(std::isnan(num(ui, "a/frame", "scale")), "and goes with the state");
}

CASE(closing_the_instance_stops_its_machines) {
    Ui ui = two_buttons();
    ui.find("a/frame").set_state("hover", true);
    frame(ui, 0.05);
    ui.close();
    CHECK_EQ(0, ui.active());
    CHECK_EQ("", ui.machine_state("a", "look"));
}
