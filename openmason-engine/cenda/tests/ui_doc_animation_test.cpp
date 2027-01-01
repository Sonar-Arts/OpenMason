// Keyframe sampling, easing, clocks, style transitions and transform origins in running documents.
#include "ui_doc_rig.hpp"

#include <cmath>
#include <stdexcept>

using namespace doc_rig;

static float curve(const std::string& easing, float x) {
    if (easing == "linear") return x;
    if (easing == "ease-in") return x * x * x;
    if (easing == "ease-out") return 1.0f - (1.0f - x) * (1.0f - x) * (1.0f - x);
    if (easing == "ease-in-out") {
        const float m = -2.0f * x + 2.0f;
        return x < 0.5f ? 4.0f * x * x * x : 1.0f - m * m * m / 2.0f;
    }
    return x >= 1.0f ? 1.0f : 0.0f;  // step
}

// --- Clip sampling --------------------------------------------------------------------------------

static Doc panel_doc() {
    return screen("t:ui/anim", box("root").kids(
        box("panel").style("opacity", 1).style("width", "50%"),
        label("title", "A"),
        node("icon", "Image").prop("source", "sheet#a")));
}

// opacity 0 → 1 (ease-out) over 1 s, translate-y 20 → 0, a colour, a percentage width and a flipbook.
static Clip intro() {
    return clip("intro", 1, "once",
        track("panel", "style:opacity", key(0, 0, "ease-out"), key(1, 1)),
        track("panel", "style:translate-y", key(0, 20), key(1, 0)),
        track("panel", "style:background-color", key(0, "#000000FF"), key(1, "#FF8000FF")),
        track("panel", "style:width", key(0, "0%"), key(1, "100%")),
        track("icon", "prop:source", key(0, "sheet#a"), key(0.5, "sheet#b"), key(0.75, "sheet#c")),
        track("title", "style:visibility", key(0, "hidden"), key(0.5, "visible")));
}

static std::vector<double> sample(double step, double until) {
    Ui ui = run(panel_doc());
    ui.play(intro());
    const int n = static_cast<int>(std::round(until / step));
    for (int i = 0; i < n; i++) {
        ui.clock_advance("ui", step);
    }
    frame(ui, 0);  // one sample at the final reading
    const double t = ui.clock();
    return {num(ui, "panel", "opacity"), num(ui, "panel", "translate-y"), t};
}

CASE(keys_interpolate_by_logical_type_at_fixed_times) {
    Ui ui = run(panel_doc());
    ui.play(intro());
    ui.resolve_styles();
    CHECK_EQ(0.0, num(ui, "panel", "opacity"), "first frame shows at once");
    CHECK_EQ(20.0, num(ui, "panel", "translate-y"));

    frame(ui, 0.25);
    CHECK_NEAR(curve("ease-out", 0.25f), num(ui, "panel", "opacity"), 1e-6);
    CHECK_NEAR(15.0, num(ui, "panel", "translate-y"), 1e-9);
    CHECK_EQ("#402000FF", shown(ui, "panel", "background-color"), "per-channel lerp, rounded");
    CHECK_EQ("25%", shown(ui, "panel", "width"), "percent lengths lerp as percent");
    CHECK_EQ("sheet#a", ui.find("icon").prop("source"), "sprite frames switch at their key");
    CHECK_EQ("visible", shown(ui, "title", "visibility"), "visible for the whole transition");

    frame(ui, 0.25);
    CHECK_EQ("sheet#b", ui.find("icon").prop("source"));
    frame(ui, 0.3);
    CHECK_EQ("sheet#c", ui.find("icon").prop("source"));
    frame(ui, 0.3);
    CHECK_EQ(1.0, num(ui, "panel", "opacity"));
    CHECK_EQ("#FF8000FF", shown(ui, "panel", "background-color"));
    CHECK_EQ(0, ui.active(), "a one-shot clip ends");
    CHECK_EQ(1.0, num(ui, "panel", "opacity"), "and holds its last values");
}

CASE(sampling_depends_only_on_the_clock_reading_not_on_frame_steps) {
    // The preview and the game step their clocks differently; the same reading shows the same frame.
    // (Binary-fraction steps, so every host reaches exactly 0.625 s.)
    const std::vector<double> fine = sample(1 / 128.0, 0.625);
    const std::vector<double> coarse = sample(1 / 32.0, 0.625);
    const std::vector<double> once = sample(0.625, 0.625);
    CHECK_NEAR(0.625, fine[2], 0);
    CHECK_NEAR(fine[0], coarse[0], 0);
    CHECK_NEAR(fine[0], once[0], 0);
    CHECK_NEAR(fine[1], coarse[1], 0);
    CHECK_NEAR(fine[1], once[1], 0);
}

CASE(every_easing_follows_the_engine_curve) {
    for (const char* easing : {"linear", "ease-in", "ease-out", "ease-in-out", "step"}) {
        Ui ui = run(panel_doc());
        ui.play(clip("e", 1, "once",
            track("panel", "style:translate-x", key(0, 0, easing), key(1, 100))));
        for (double t : {0.1, 0.4, 0.7}) {
            frame(ui, t - ui.clock());
            CHECK_NEAR(100 * curve(easing, static_cast<float>(t)), num(ui, "panel", "translate-x"), 1e-4,
                std::string(easing) + " at " + show(t));
        }
    }
}

CASE(loop_and_ping_pong_wrap_clip_time) {
    const Clip c = clip("l", 1, "loop", track("panel", "style:translate-x", key(0, 0), key(1, 10)));
    Ui ui = run(panel_doc());
    ui.play(c);
    frame(ui, 1.25);
    CHECK_NEAR(2.5, num(ui, "panel", "translate-x"), 1e-9);
    Ui pp = run(panel_doc());
    pp.play(c, {.loop = "ping-pong"});
    frame(pp, 1.25);
    CHECK_NEAR(7.5, num(pp, "panel", "translate-x"), 1e-9, "reflects on the way back");
    CHECK_EQ(1, pp.active(), "loops never end on their own");
}

CASE(events_fire_once_when_crossed_including_across_a_loop_wrap) {
    const Clip c = with_events(clip("ev", 1, "loop",
        track("panel", "style:translate-x", key(0, 0), key(1, 10))), {{0.0, "start"}, {0.5, "mid"}});
    Lines log;
    Ui ui = run(panel_doc());
    ui.play(c, {}, &log);
    CHECK_EQ(list("event:start"), log, "time-0 events fire on the first sample");
    frame(ui, 0.6);
    frame(ui, 0.6);  // wraps to 0.2: "start" is crossed again, "mid" not yet
    CHECK_EQ(list("event:start", "event:mid", "event:start"), log);
}

CASE(speed_changes_and_seeks_rebase_without_jumps) {
    Ui ui = run(panel_doc());
    const double t = ui.play(clip("s", 4, "once",
        track("panel", "style:translate-x", key(0, 0), key(4, 40))));
    frame(ui, 1);
    ui.set_speed(t, 2);
    frame(ui, 0);
    CHECK_NEAR(10, num(ui, "panel", "translate-x"), 1e-9, "no jump at the speed change");
    frame(ui, 0.5);
    CHECK_NEAR(20, num(ui, "panel", "translate-x"), 1e-9);
    ui.set_speed(t, 0);
    frame(ui, 5);
    CHECK_NEAR(20, num(ui, "panel", "translate-x"), 1e-9, "speed 0 pauses");
    ui.seek(t, 3);
    ui.resolve_styles();
    CHECK_NEAR(30, num(ui, "panel", "translate-x"), 1e-9);
}

CASE(tracks_that_cannot_play_are_reported_and_skipped) {
    Ui ui = run(panel_doc());
    const Clip c = clip("bad", 1, "once",
        track("ghost", "style:opacity", key(0, 0), key(1, 1)),
        track("panel", "style:opacity", key(0, 0), key(1, 7)),
        track("title", "prop:nonsense", key(0, 1)),
        track("panel", "style:translate-x", key(0, 0), key(1, 10)));
    ui.play(c);
    frame(ui, 0.5);
    CHECK(ui.has("ANIMATION_TRACK"));
    int animation_tracks = 0;
    const std::vector<Finding> all = ui.diagnostics();
    for (const Finding& d : all) {
        if (d.code == "ANIMATION_TRACK") animation_tracks++;
    }
    CHECK_EQ(3, animation_tracks, show(all));
    CHECK_NEAR(5, num(ui, "panel", "translate-x"), 1e-9, "the valid track still plays");
    CHECK_EQ(1, num(ui, "panel", "opacity"), "the unfit one leaves the cascade alone");
}

CASE(reduced_motion_jumps_one_shots_to_the_end_and_holds_loops_on_the_first_frame) {
    Lines log;
    Ui ui = run(panel_doc());
    ui.preferences(true, 1);
    ui.play(with_events(intro(), {{1.0, "end"}}), {}, &log);
    ui.resolve_styles();
    CHECK_EQ(1.0, num(ui, "panel", "opacity"));
    CHECK_EQ(list("event:end", "done"), log, "events still fire");
    Ui loop = run(panel_doc());
    loop.preferences(true, 1);
    loop.play(clip("l", 1, "loop", track("panel", "style:translate-x", key(0, 3), key(1, 10))));
    frame(loop, 0.5);
    CHECK_EQ(3, num(loop, "panel", "translate-x"));
}

CASE(var_keys_resolve_against_the_element) {
    Ui ui = run(screen("t:ui/v", box("root").style("--accent", "#00FF00FF").kids(box("panel"))));
    ui.play(clip("v", 1, "once",
        track("panel", "style:color", key(0, "#000000FF"), key(1, "var(--accent)"))));
    frame(ui, 1);
    CHECK_EQ("#00FF00FF", shown(ui, "panel", "color"));
    Strings none;
    for (const Finding& d : ui.diagnostics()) {
        none.push_back(show(d));
    }
    CHECK(none.empty(), show(none));
}

// --- Curves and transform origins -----------------------------------------------------------------

static const Array EASE = arr(0.25, 0.1, 0.25, 1);

static Clip clip_keys(const Key& first, const Key& second) {
    return doc_rig::clip("c", 1, "once", track("panel", "style:translate-x", first, second));
}

// A 100×40 card at (50, 50) whose sprite has its pivot at the bottom-left.
static Doc card() {
    return screen("t:ui/o", box("root").style("width", 400).style("height", 300).kids(
        node("card", "Image").prop("source", "sheet#corner").style("position", "absolute").style("left", 50)
            .style("top", 50).style("width", 100).style("height", 40).style("scale", 2)));
}

static Ui laid_card(const Doc& doc, const Context& context) {
    return doc_rig::laid(doc, context, 400, 300, 1);
}

CASE(key_and_transition_curves_override_their_named_easing) {
    Ui ui = run(screen("t:ui/c", box("root").kids(box("panel").name("panel").cls("p")),
        sheet("s"), sheet("t", obj(), list(), rule("#panel.moved", {tr("translate-y", 1, "linear", 0, EASE)},
            "translate-y", 100))));
    const Clip c = clip_keys(key(0, 0, "step", EASE), key(1, 100));
    ui.play(c);
    frame(ui, 0.5);
    CHECK_NEAR(80.24033877, num(ui, "panel", "translate-x"), 1e-4, "the curve, not STEP");

    ui.find("panel").add_class("moved");
    ui.resolve_styles();
    frame(ui, 0.5);
    CHECK_NEAR(80.24033877, num(ui, "panel", "translate-y"), 1e-4, "transitions honour their curve too");

    ui.tween("panel", obj("opacity", 0), 1, "linear", {.bezier = EASE});
    frame(ui, 0.5);
    CHECK_NEAR(1 - 0.8024033877, num(ui, "panel", "opacity"), 1e-4, "and tweens");
}

CASE(scale_and_rotate_turn_about_the_transform_origin_or_the_sprite_pivot) {
    Ui centred = laid_card(card(), Context().without_pixel_grid());
    const Rect centred_expected{0, 30, 200, 80};
    CHECK_EQ(centred_expected, centred.find("card").paint_bounds(), "no pivot known: the centre");

    Ui pivoted = laid_card(card(), Context().without_pixel_grid().with_pivot("sheet#corner", 0, 1));
    const Rect pivoted_expected{50, 10, 200, 80};
    CHECK_EQ(pivoted_expected, pivoted.find("card").paint_bounds(),
        "grows up and right from the sprite's bottom-left pivot (50, 90)");

    Element card_element = pivoted.find("card");
    card_element.set_style("transform-origin-x", "100%");
    card_element.set_style("transform-origin-y", 0);
    pivoted.update();
    const Rect origin_expected{-50, 50, 200, 80};
    CHECK_EQ(origin_expected, card_element.paint_bounds(), "an explicit origin beats the pivot: (150, 50)");
}

// --- Curves that go past their ends -----------------------------------------------------------------

// Half way up at 1.0875 and beyond: "back out". Its mirror image winds up below 0 first.
static const Array PAST = arr(0.34, 1.56, 0.64, 1), WIND_UP = arr(0.36, 0, 0.66, -0.56);

static Ui tweened(const Object& from, const Object& to, const Array& bezier, double at) {
    Ui ui = run(screen("t:ui/past", box("root").kids(box("panel"))));
    ui.tween("panel", to, 1, "linear", {.from = from, .bezier = bezier});
    frame(ui, at);
    return ui;
}

// What `property` shows then.
static Value midway(const std::string& property, const Value& from, const Value& to, const Array& bezier, double at) {
    Ui ui = tweened(obj(property, from), obj(property, to), bezier, at);
    return shown(ui, "panel", property);
}

CASE(a_curve_may_go_past_the_end_and_lands_on_it) {
    Ui ui = tweened(obj("translate-x", 0), obj("translate-x", 100), PAST, 0.6);
    CHECK(num(ui, "panel", "translate-x") > 105, "was " + show(num(ui, "panel", "translate-x")));
    frame(ui, 0.4);
    CHECK_EQ(100.0, num(ui, "panel", "translate-x"));
    Ui back = tweened(obj("translate-x", 0), obj("translate-x", 100), WIND_UP, 0.4);
    CHECK(num(back, "panel", "translate-x") < -5, "was " + show(num(back, "panel", "translate-x")));
    Ui percent = tweened(obj("translate-x", "0%"), obj("translate-x", "50%"), PAST, 0.6);
    CHECK(text(shown(percent, "panel", "translate-x")).starts_with("5"), show(shown(percent, "panel", "translate-x")));
    CHECK(!(shown(percent, "panel", "translate-x") == Value("50%")));
}

CASE(key_tracks_and_transitions_go_past_their_ends_too) {
    Ui ui = run(screen("t:ui/past", box("root").kids(box("panel").name("panel").cls("p")),
        sheet("t", rule("#panel.moved", {tr("translate-y", 1, "linear", 0, PAST)}, "translate-y", 100))));
    ui.play(clip_keys(key(0, 0, "linear", PAST), key(1, 100)));
    ui.find("panel").add_class("moved");
    ui.resolve_styles();
    frame(ui, 0.6);
    CHECK(num(ui, "panel", "translate-x") > 105);
    CHECK(num(ui, "panel", "translate-y") > 105);
    frame(ui, 0.5);
    CHECK_EQ(100.0, num(ui, "panel", "translate-x"));
    CHECK_EQ(100.0, num(ui, "panel", "translate-y"));
}

CASE(what_has_limits_stays_inside_them) {
    CHECK_EQ(1.0, midway("opacity", 0, 1, PAST, 0.6));
    CHECK_EQ(0.0, midway("opacity", 0, 1, WIND_UP, 0.4));
    CHECK(number(midway("opacity", 0, 0.5, PAST, 0.6)) > 0.52, "there is room above");
    CHECK_EQ(0.0, midway("width", 100, 0, PAST, 0.6), "no size is negative");
    CHECK_EQ("#FF0000FF", midway("background-color", "#000000FF", "#FF0000FF", PAST, 0.6));
    CHECK_EQ("#000000FF", midway("background-color", "#000000FF", "#FF0000FF", WIND_UP, 0.4));
}

// --- Clocks ---------------------------------------------------------------------------------------

static Clip slide(const std::string& id, const std::string& target) {
    return clip(id, 1, "once", track(target, "style:translate-x", key(0, 0), key(1, 100)));
}

static Ui two_panels() {
    return run(screen("t:ui/t", box("root").kids(box("menu"), box("world_hint"))));
}

static PlayOptions on(const std::string& clock) {
    PlayOptions options;
    options.clock = clock;
    return options;
}

CASE(paused_gameplay_freezes_game_clips_but_not_ui_ones) {
    Ui ui = two_panels();
    ui.play(slide("menu_in", "menu"), on("ui"));
    ui.play(slide("hint", "world_hint"), on("game"));
    // Running: the host advances both clocks by the frame time.
    ui.clock_advance("game", 0.25);
    frame(ui, 0.25);
    CHECK_NEAR(25, num(ui, "menu", "translate-x"), 1e-6);
    CHECK_NEAR(25, num(ui, "world_hint", "translate-x"), 1e-6);
    // Paused: only the UI clock advances (GameUiDocuments.frame with gameRunning = false).
    frame(ui, 0.5);
    CHECK_NEAR(75, num(ui, "menu", "translate-x"), 1e-6, "the pause menu keeps animating");
    CHECK_NEAR(25, num(ui, "world_hint", "translate-x"), 1e-6, "gameplay feedback waits for the game");
}

CASE(external_clocks_sample_the_hosts_deterministic_time) {
    Ui ui = two_panels();
    ui.clock_define("battle");
    ui.clock_set("battle", 10);
    ui.play(slide("strike", "menu"), on("battle"));
    frame(ui, 3);  // UI frames alone do nothing to an encounter clip
    CHECK_NEAR(0, num(ui, "menu", "translate-x"), 1e-9);
    ui.clock_set("battle", 10.4);  // slow-motion or not, the encounter says where it is
    frame(ui, 0);
    CHECK_NEAR(40, num(ui, "menu", "translate-x"), 1e-6);
    ui.clock_set("battle", 10.1);  // a replay rewinds
    frame(ui, 0);
    CHECK_NEAR(10, num(ui, "menu", "translate-x"), 1e-6);
}

CASE(unknown_clocks_are_refused_and_the_ui_clock_follows_frames_only) {
    Ui ui = two_panels();
    CHECK_THROWS(std::invalid_argument, ui.play(slide("x", "menu"), on("intro")));
    CHECK_THROWS(std::invalid_argument, ui.clock_set("ui", 5));
    ui.clock_advance("ui", -1);
    ui.clock_advance("ui", NAN);
    CHECK_EQ(0, ui.clock(), "non-positive and non-finite steps are ignored");
}

// --- Style transitions ----------------------------------------------------------------------------

// animation.cpp: opacity still fades under reduced motion, this briefly.
static const double REDUCED_FADE_SECONDS = 0.15;

// A button that scales and brightens on hover (transform + colour, no relayout).
static Doc button() {
    return screen("t:ui/btn", box("root").kids(node("play", "Button").cls("btn")),
        sheet("s",
            rule(".btn", {tr("scale", 0.2), tr("background-color", 0.2)},
                "scale", 1, "background-color", "#202020FF"),
            rule(".btn:hover", {tr("scale", 0.2), tr("background-color", 0.2)},
                "scale", 1.2, "background-color", "#A0A0A0FF"),
            rule(".btn.big", {tr("all", 0.5)}, "translate-x", 10, "width", 300)));
}

CASE(hover_animates_with_no_script_involved) {
    Ui ui = run(button());
    Element play = ui.find("play");
    CHECK_EQ(1, num(ui, "play", "scale"), "the first resolve never transitions");
    play.set_state("hover", true);  // what the input router does
    ui.resolve_styles();
    CHECK_NEAR(1, num(ui, "play", "scale"), 1e-9, "starts from what was shown");
    frame(ui, 0.1);
    CHECK_NEAR(1.1, num(ui, "play", "scale"), 1e-6);
    CHECK_EQ("#606060FF", shown(ui, "play", "background-color"));
    frame(ui, 0.1);
    CHECK_NEAR(1.2, num(ui, "play", "scale"), 1e-6);

    play.set_state("hover", false);
    ui.resolve_styles();  // hosts resolve on render; the transition starts at this clock reading
    frame(ui, 0.05);
    CHECK_NEAR(1.15, num(ui, "play", "scale"), 1e-6, "un-hover eases back from the shown 1.2");
    play.set_state("hover", true);
    ui.resolve_styles();
    frame(ui, 0.1);
    CHECK_NEAR(1.175, num(ui, "play", "scale"), 1e-6, "re-hover mid-way starts from the current value");
    frame(ui, 0.2);
    CHECK_NEAR(1.2, num(ui, "play", "scale"), 1e-6);
    CHECK_EQ(0, ui.active_transitions(), "finished transitions clear their layer");
    CHECK_NULL(play.animated_style("scale"));
}

CASE(class_toggles_and_inline_writes_from_code_trigger_transitions) {
    Ui ui = run(button());
    Element play = ui.find("play");
    play.add_class("big");
    ui.resolve_styles();
    frame(ui, 0.25);
    CHECK_NEAR(5, num(ui, "play", "translate-x"), 1e-6, "'all' covers paint properties");
    CHECK_EQ(300.0, shown(ui, "play", "width"), "'all' never animates layout: it relayouts");

    play.set_style("background-color", "#FFFFFFFF");  // a script's inline write
    ui.resolve_styles();
    frame(ui, 0.1);
    CHECK(!(shown(ui, "play", "background-color") == Value("#FFFFFFFF")), "eases");
    frame(ui, 0.1);
    CHECK_EQ("#FFFFFFFF", shown(ui, "play", "background-color"));
}

CASE(delay_holds_the_old_value_and_unset_ends_settle_on_the_cascade) {
    const Doc doc = screen("t:ui/d", box("root").kids(box("panel").cls("p")),
        sheet("s", rule(".p.on", {tr("opacity", 0.2, "linear", 0.1)}, "opacity", 0.5),
            rule(".p", {tr("opacity", 0.2)})));
    Ui ui = run(doc);
    ui.find("panel").add_class("on");
    ui.resolve_styles();
    frame(ui, 0.05);
    CHECK_NEAR(1, num(ui, "panel", "opacity"), 1e-9, "the unset start is the neutral 1, held through the delay");
    frame(ui, 0.15);
    CHECK_NEAR(0.75, num(ui, "panel", "opacity"), 1e-9);
    frame(ui, 0.15);
    CHECK_NEAR(0.5, num(ui, "panel", "opacity"), 1e-9);

    ui.find("panel").remove_class("on");  // opacity is unset again: transition to neutral, then nothing
    ui.resolve_styles();
    frame(ui, 0.1);
    CHECK_NEAR(0.75, num(ui, "panel", "opacity"), 1e-9);
    frame(ui, 0.15);
    CHECK_NULL(shown(ui, "panel", "opacity"));
}

CASE(reduced_motion_jumps_motion_and_shortens_fades) {
    Ui ui = run(button());
    ui.preferences(true, 1);
    ui.find("play").set_state("hover", true);
    ui.resolve_styles();
    CHECK_NEAR(1.2, num(ui, "play", "scale"), 1e-9, "motion jumps");
    frame(ui, REDUCED_FADE_SECONDS / 2);
    CHECK(!(shown(ui, "play", "background-color") == Value("#A0A0A0FF")), "colour still fades");
    frame(ui, REDUCED_FADE_SECONDS / 2 + 1e-6);
    CHECK_EQ("#A0A0A0FF", shown(ui, "play", "background-color"), "within the shortened 0.15 s");
}

CASE(reduced_motion_marks_the_root_so_sheets_can_author_alternates) {
    const Doc doc = screen("t:ui/r", box("root").kids(box("panel").cls("p")),
        sheet("s", rule(".p", {tr("translate-y", 0.3)}, "translate-y", 0),
            rule(".sb-reduced-motion .p", {tr("opacity", 0.3)}, "opacity", 0.9)));
    Ui ui = run(doc);
    CHECK_NULL(shown(ui, "panel", "opacity"));
    ui.preferences(true, 1);
    ui.resolve_styles();
    CHECK(ui.root().has_class("sb-reduced-motion"));
    frame(ui, 1);
    CHECK_NEAR(0.9, num(ui, "panel", "opacity"), 1e-9, "the authored alternate applies");
}
