// Behaviour graphs and Lua driving a screen and its animations: GraphRuntimeTest and ScriptAnimationTest translated
// method by method. The documents, steps and expected values are those of the Java tests.
#include "ui_doc_script_samples.hpp"

#include <algorithm>

using namespace doc_rig;

// GraphRuntimeTest's host adds a synchronous resume action to the shared held-ping host.
static void register_resume(PingHost& h, Strings& calls) {
    h.host.action("test:net.resume", type_object(), [&](const Call&) -> std::optional<Value> {
        calls.push_back("resume");
        return Value();
    }, {.contract = "test:net"});
}

static ScriptDiagnostic first(ScriptRig& rig, const std::string& code) {
    for (const ScriptDiagnostic& d : rig.diagnostics()) if (d.code == code) return d;
    return {};
}

static bool has_code(ScriptRig& rig, const std::string& code) {
    const Strings codes = rig.codes();
    return std::ranges::find(codes, code) != codes.end();
}

// --- a graph drives a screen ---

// Click counts, a formatted label, a branch, an awaited fade and an action: all from the graph.
static Doc counter_screen() {
    const Doc doc = declared(screen("t:ui/graph", root(button("resume"), label("status", "idle").name("status"),
                                                     box("panel").name("panel").style("width", 50).style("height", 20))));
    return doc.with_graph(GraphBuilder("behaviors")
                              .var("clicks", "int", 0)
                              .node("on_resume", "ui:event.click", "target", "resume")
                              .node("count", "ui:variable.increment", "variable", "clicks")
                              .node("get", "ui:variable.get", "variable", "clicks")
                              .node("fmt", "ui:format", "template", "clicked {n}")
                              .node("show", "ui:element.set-text", "target", "status")
                              .node("enough", "ui:compare", "op", "ge", "=b", 2)
                              .node("branch", "ui:flow.branch")
                              .node("fade", "ui:anim.tween", "target", "panel", "property", "opacity", "=value", 0, "=duration", 0.5)
                              .node("go", "ui:action.request", "action", "test:net.resume")
                              .link("on_resume.then", "count.exec").link("count.then", "show.exec")
                              .link("get.value", "fmt.n").link("fmt.text", "show.text")
                              .link("show.then", "branch.exec").link("get.value", "enough.a").link("enough.result", "branch.condition")
                              .link("branch.true", "fade.exec").link("fade.then", "go.exec")
                              .build());
}

CASE(a_graph_drives_events_state_branches_animation_and_actions) {
    PingHost h;
    Strings calls;
    register_resume(h, calls);
    ScriptRig rig(counter_screen(), fixed_text(), &h.host);
    CHECK(rig.diagnostics().empty(), show(rig.diagnostics()));
    CHECK_EQ(list("behaviors.graph.lua"), rig.modules());
    rig.click("resume");
    CHECK_EQ("clicked 1", rig.text("status"));
    CHECK(calls.empty());
    rig.click("resume");
    CHECK_EQ("clicked 2", rig.text("status"));
    rig.frame(0.25);
    const double half = rig.el("panel").number("opacity", 1);
    CHECK(half > 0.3 && half < 0.7, "half-way through the fade: " + show(half));
    CHECK(calls.empty(), "the request waits for the tween");
    rig.frame(0.3);
    rig.frame(0.016);
    CHECK_EQ(list("resume"), calls, "the awaited tween completed, then the action ran");
}

// --- Lua and graphs together ---

static const std::string CODE = R"(
        local M = {}

        --- Formats a score for the label.
        ---@param points integer
        ---@return string text
        function M.describe(points)
          return "score " .. points
        end

        function M.on_open(ui)
          ui.on("from_graph", function(args) ui.q("#lua"):setText("lua got " .. args.n) end)
          ui.q("#poke"):on("click", function() ui.raise("from_lua", { score = 7 }) end)
        end
        return M
    )";

static Doc mixed_screen() {
    const Doc doc = screen("t:ui/mixed", root(button("poke"), label("graph", "-").name("graph"), label("lua", "-").name("lua")))
                        .with_code(CODE);
    return doc.with_graph(GraphBuilder("bridge")
                              .node("on_score", "ui:event.custom", "name", "from_lua", "params", graph_params(list("score", "int")))
                              .node("describe", "lua:call", "function", "describe")
                              .node("show", "ui:element.set-text", "target", "graph")
                              .node("answer", "ui:event.raise", "name", "from_graph", "params", graph_params(list("n", "int")))
                              .link("on_score.then", "describe.exec").link("on_score.score", "describe.points")
                              .link("describe.then", "show.exec").link("describe.text", "show.text")
                              .link("show.then", "answer.exec").link("on_score.score", "answer.n")
                              .build());
}

CASE(a_graph_calls_a_lua_function_and_handles_an_event_raised_from_lua) {
    ScriptRig rig(mixed_screen());
    CHECK(rig.diagnostics().empty(), show(rig.diagnostics()));
    CHECK_EQ(list("main.lua", "bridge.graph.lua"), rig.modules());
    rig.click("poke");
    CHECK_EQ("score 7", rig.text("graph"), "Lua raised, the graph handled it and called M.describe");
    CHECK_EQ("lua got 7", rig.text("lua"), "the graph raised back and Lua handled it");
}

// --- isolation, lifetime ---

// This is GraphRuntimeTest's counter component, not the scripted one in ui_doc_script_samples.hpp.
static Doc graph_counter() {
    const Doc comp = component("t:ui/counter", box("croot").style("width", 100).style("height", 40).kids(
                                   button("plus"), label("value", "0").name("value")), contract({}));
    return comp.with_graph(GraphBuilder("count")
                               .var("n", "int", 0)
                               .node("click", "ui:event.click", "target", "plus")
                               .node("inc", "ui:variable.increment", "variable", "n")
                               .node("get", "ui:variable.get", "variable", "n")
                               .node("show", "ui:element.set-text", "target", "value")
                               .link("click.then", "inc.exec").link("inc.then", "show.exec").link("get.value", "show.text")
                               .build());
}

CASE(graph_instances_share_no_state) {
    const Doc comp = graph_counter();
    const Doc doc = screen("t:ui/two", root(inst("a", "t:ui/counter", obj()), inst("b", "t:ui/counter", obj())));
    ScriptRig rig(doc, fixed_text().with_component(comp));
    CHECK(rig.diagnostics().empty(), show(rig.diagnostics()));
    CHECK_EQ(list("count.graph.lua@a", "count.graph.lua@b"), rig.modules());
    rig.click("a/plus");
    rig.click("a/plus");
    rig.click("b/plus");
    CHECK_EQ("2", rig.text("a/value"));
    CHECK_EQ("1", rig.text("b/value"), "each instance runs the graph in its own environment");
}

static Doc delayed_screen() {
    return screen("t:ui/delay", root(button("go"), label("out", "-").name("out"))).with_graph(
        GraphBuilder("delay")
            .node("click", "ui:event.click", "target", "go")
            .node("wait", "ui:flow.wait", "=seconds", 1)
            .node("write", "ui:element.set-text", "target", "out", "=text", "late")
            .link("click.then", "wait.exec").link("wait.then", "write.exec")
            .build());
}

CASE(a_delayed_handler_never_touches_a_closed_or_reloaded_screen) {
    ScriptRig rig(delayed_screen());
    rig.click("go");
    rig.reload(delayed_screen());
    rig.frame(1.5);
    rig.frame(0.016);
    CHECK_EQ("-", rig.text("out"), "the reload cancelled the waiting task");
    rig.click("go");
    rig.frame(1.5);
    rig.frame(0.016);
    CHECK_EQ("late", rig.text("out"), "a fresh click after the reload still works");
    rig.click("go");
    rig.close_scripts();
    rig.frame(1.5);
    CHECK_EQ(0, rig.pending());
}

// --- converters, errors, debugging ---

CASE(a_pure_graph_function_is_a_binding_converter) {
    PingHost h;
    Strings calls;
    register_resume(h, calls);
    const Doc doc = declared(screen("t:ui/conv", root(box("badge").name("badge").style("width", 10)
                                                        .style("height", 10).bind("style:display", "session.online", "to-target", "display_if"))))
                        .with_graph(GraphBuilder("convert")
                                        .function("display_if", [](GraphBody& f) {
                                            f.in("online", "bool").out("display", "string")
                                                .node("entry", "ui:function.entry")
                                                .node("pick", "ui:select", "=a", "flex", "=b", "none")
                                                .node("ret", "ui:function.return")
                                                .link("entry.online", "pick.condition").link("pick.value", "ret.display");
                                        })
                                        .build());
    ScriptRig rig(doc, fixed_text(), &h.host);
    CHECK(rig.diagnostics().empty(), show(rig.diagnostics()));
    CHECK_EQ("none", rig.el("badge").keyword("display", "?"));
}

CASE(runtime_errors_point_at_the_originating_node) {
    const Doc doc = screen("t:ui/err", root(button("go"), label("out", "-").name("out"))).with_graph(
        GraphBuilder("faulty")
            .node("click", "ui:event.click", "target", "go")
            .node("ok", "ui:element.set-text", "target", "out", "=text", "before")
            .node("bad", "ui:element.set-prop", "target", "out", "property", "nonsense", "=value", 1)
            .link("click.then", "ok.exec").link("ok.then", "bad.exec")
            .build());
    ScriptRig rig(doc);
    rig.click("go");
    const ScriptDiagnostic d = first(rig, "RUNTIME");
    CHECK_EQ("RUNTIME", d.code, show(rig.diagnostics()));
    CHECK_EQ("faulty#bad", d.node, show(d));
    CHECK_EQ("faulty.graph.lua", d.chunk);
    CHECK_EQ("-", rig.text("out"), "the failed dispatch rolled back the earlier write");
    CHECK(has_code(rig, "HANDLER_DISABLED"));
}

CASE(an_invalid_graph_is_reported_per_node_and_not_run) {
    const Doc doc = screen("t:ui/bad", root(button("go"))).with_graph(GraphBuilder("broken")
                                                                        .node("click", "ui:event.click", "target", "missing")
                                                                        .node("loop", "ui:log", "=message", "x")
                                                                        .link("click.then", "loop.exec").link("loop.then", "loop.exec")
                                                                        .build());
    ScriptRig rig(doc);
    std::vector<ScriptDiagnostic> graph;
    for (const ScriptDiagnostic& d : rig.diagnostics()) if (d.code == "GRAPH_INVALID") graph.push_back(d);
    CHECK(std::ranges::any_of(graph, [](const ScriptDiagnostic& d) {
        return d.node == "broken#click" && d.message.starts_with("MISSING_ELEMENT");
    }), show(graph));
    CHECK(std::ranges::any_of(graph, [](const ScriptDiagnostic& d) {
        return d.node == "broken#loop" && d.message.starts_with("SYNC_CYCLE");
    }), show(graph));
    CHECK(rig.modules().empty(), "an invalid graph never runs");
}

CASE(the_debugger_traces_nodes_watches_values_and_pauses_at_breakpoints) {
    PingHost h;
    Strings calls;
    register_resume(h, calls);
    ScriptRig rig(counter_screen(), fixed_text(), &h.host, {.graph_debug = true});
    Value debug = rig.ui.call("graph_debug");
    CHECK_NOT_NULL(debug);
    rig.ui.call("breakpoint", arr("behaviors#show", true));
    rig.click("resume");

    debug = rig.ui.call("graph_debug");
    CHECK_EQ(1, get(debug, "paused").array()->size(), "paused before 'show'");
    CHECK_EQ("idle", rig.text("status"));
    debug = rig.ui.call("graph_debug");
    CHECK_EQ(1, number(item(get(get(debug, "hits"), "behaviors#count"), 1)));
    debug = rig.ui.call("graph_debug");
    CHECK(get(get(debug, "values"), "behaviors#get.value").is_null(), "a statement's inputs evaluate after its breakpoint");

    debug = rig.ui.call("graph_debug");
    const double token = number(item(item(get(debug, "paused"), 0), 0));
    rig.ui.call("graph_resume", arr(token));
    rig.frame(0.016);
    CHECK_EQ("clicked 1", rig.text("status"), "resumed at the next frame");
    debug = rig.ui.call("graph_debug");
    CHECK_EQ(1, get(get(debug, "values"), "behaviors#get.value"));
    debug = rig.ui.call("graph_debug");
    CHECK_EQ("clicked 1", get(get(debug, "values"), "behaviors#fmt.text"));
    debug = rig.ui.call("graph_debug");
    CHECK(get(get(debug, "hits"), "behaviors#fade").is_null(), "the false branch never reached the fade");
    debug = rig.ui.call("graph_debug");
    CHECK(!texts(get(debug, "trace")).empty());
}

// --- budget stops ---

static const std::string BUSY = R"(
        local M = {}
        --- Spins for a while.
        ---@param n integer
        ---@return integer total
        function M.spin(n)
          local t = 0
          for i = 1, n do t = t + i % 7 end
          return t
        end
        return M
    )";

static Doc busy_screen() {
    return screen("t:ui/busy", root(button("go"), label("out", "-").name("out"))).with_code(BUSY).with_graph(
        GraphBuilder("busy")
            .node("click", "ui:event.click", "target", "go")
            .node("spin", "lua:call", "function", "spin", "=n", 2'000'000'000)
            .node("show", "ui:element.set-text", "target", "out")
            .link("click.then", "spin.exec").link("spin.then", "show.exec").link("spin.total", "show.text")
            .build());
}

DATA_CASE(deadline_stops_point_at_the_calling_node) {
    ScriptRig rig(busy_screen(), fixed_text(), nullptr, {.deadline_ms = 30});
    rig.click("go");
    const ScriptDiagnostic d = first(rig, "DEADLINE");
    CHECK_EQ("DEADLINE", d.code, show(rig.diagnostics()));
    CHECK_EQ("busy#spin", d.node, "the Lua frame is main.lua; the graph frame below names the node");
    CHECK_EQ("-", rig.text("out"));
}

CASE(instruction_budget_stops_point_at_the_calling_node) {
    ScriptRig rig(busy_screen(), fixed_text(), nullptr, {.instruction_budget = 100'000});
    rig.click("go");
    const ScriptDiagnostic d = first(rig, "BUDGET");
    CHECK_EQ("BUDGET", d.code, show(rig.diagnostics()));
    CHECK_EQ("busy#spin", d.node);
}

// --- Lua and compiled graphs drive the shared sampler ---

/** {@code slide}: translate-x 0 → 100 over 1 s; {@code fade}: opacity 1 → 0 over 1 s. */
template <typename... Sheets>
static Doc stage(const Sheets&... sheets) {
    const Machine m = machine("screen", "manual", "", "shown", {state("hidden", "fade"), state("shown")});
    const Doc doc = screen("t:ui/stage",
                           box("root").style("width", 400).style("height", 300).kids(
                               box("panel").name("panel").style("width", 50).style("height", 20).style("opacity", 1),
                               node("go", "Button").name("go").style("width", 100).style("height", 30),
                               label("out", "-").name("out")),
                           sheets...)
        .with_animation(clip("slide", 1, "once", track("panel", "style:translate-x", key(0, 0), key(1, 100))))
        .with_animation(clip("fade", 1, "once", track("panel", "style:opacity", key(0, 1), key(1, 0))))
        .with_state_machine(m);
    return declare(doc, list("ui-states"));
}

CASE(lua_starts_configures_and_cancels_clips_and_tweens) {
    const Doc doc = stage().with_code(R"(
            function on_open(ui)
              ui.root:q("#go"):on("click", function()
                local h = ui.play("slide", { speed = 2 })
                ui.await(ui.sleep(0.25))
                ui.speed(h, 1)                 -- configure while it runs
                ui.await(ui.sleep(0.25))
                ui.seek("slide", 0.9)          -- by clip id
                ui.stop("slide", "end")        -- jump to the end and hold
                ui.q("#out"):setText(string.format("%.0f", ui.clock()))
              end)
            end
        )");
    ScriptRig rig(doc);
    rig.click("go");
    rig.frame(0.25);
    CHECK_NEAR(50, num(rig.ui, "panel", "translate-x"), 1e-6, "speed 2");
    rig.frame(0.125);
    CHECK_NEAR(62.5, num(rig.ui, "panel", "translate-x"), 1e-6, "then speed 1, no jump");
    rig.frame(0.125);  // at 0.5 s: seek to 0.9, then stop at the end
    CHECK_NEAR(100, num(rig.ui, "panel", "translate-x"), 1e-6, "stopped at its end");
    CHECK_EQ(0, rig.ui.active());
    CHECK(rig.diagnostics().empty(), show(rig.diagnostics()));
}

CASE(composite_add_stacks_a_shake_on_a_slide) {
    const Doc doc = stage().with_code(R"(
            function on_open(ui)
              ui.play("slide")
              ui.tween(ui.q("#panel"), { ["translate-x"] = 6 }, 0.5, "linear", { composite = "add" })
              ui.play("slide", { composite = "add", restart = false })  -- same clip+owner already runs: kept
            end
        )");
    ScriptRig rig(doc);
    rig.frame(0.25);
    CHECK_NEAR(25 + 3, num(rig.ui, "panel", "translate-x"), 1e-6, "slide 25 + half of the +6 tween");
    rig.frame(0.25);
    CHECK_NEAR(50 + 6, num(rig.ui, "panel", "translate-x"), 1e-6);
    CHECK(rig.diagnostics().empty(), show(rig.diagnostics()));
}

CASE(tweens_take_from_fill_and_clock_options) {
    const Doc doc = stage().with_code(R"(
            function on_open(ui)
              ui.tween(ui.q("#panel"), { ["translate-y"] = 10 }, 1, "linear", { from = { ["translate-y"] = 30 } })
              ui.tween(ui.q("#panel"), { opacity = 0.2 }, 1, "linear", { clock = "game", fill = "release" })
            end
        )");
    ScriptRig rig(doc);
    rig.frame(0.5);
    CHECK_NEAR(20, num(rig.ui, "panel", "translate-y"), 1e-6, "from the given start");
    CHECK_NEAR(1, num(rig.ui, "panel", "opacity"), 1e-6, "game time has not moved");
    rig.ui.clock_advance("game", 0.5);
    rig.frame(0);
    CHECK_NEAR(0.6, num(rig.ui, "panel", "opacity"), 1e-6);
    rig.ui.clock_advance("game", 0.5);
    rig.frame(0);
    CHECK_NEAR(1, num(rig.ui, "panel", "opacity"), 1e-6, "fill = release: the inline value again");
}

CASE(lua_tweens_take_css_cubic_bezier_easing) {
    const Doc doc = stage().with_code(R"lua(
            function on_open(ui)
              ui.tween(ui.q("#panel"), { ["translate-x"] = 100 }, 1, "cubic-bezier(0.25, 0.1, 0.25, 1)")
              local ok, err = pcall(ui.tween, ui.q("#panel"), { opacity = 0 }, 1, "cubic-bezier(2, 0, 1, 1)")
              ui.q("#out"):setText(ok and "accepted" or "refused")
            end
        )lua");
    ScriptRig rig(doc);
    rig.frame(0.5);
    CHECK_NEAR(80.24033877, num(rig.ui, "panel", "translate-x"), 1e-4);
    CHECK_EQ("refused", rig.text("out"), "x outside [0, 1] is an error");
}

CASE(lua_sets_ui_states_and_waits_for_arrival) {
    const Doc doc = stage().with_code(R"(
            function on_open(ui)
              ui.await(ui.setState("screen", "hidden"))
              ui.q("#out"):setText(ui.machineState("screen"))
            end
        )");
    ScriptRig rig(doc);
    rig.frame(0.5);
    CHECK_NEAR(0.5, num(rig.ui, "panel", "opacity"), 1e-6);
    CHECK_EQ("-", rig.text("out"));
    rig.frame(0.6);
    rig.frame(0);
    CHECK_EQ("hidden", rig.text("out"));
}

// The same behaviour written as a graph: play with blend, set the speed, stop at the end, set a state.
static Doc graph_stage() {
    return stage().with_graph(GraphBuilder("anim")
                                  .node("on_go", "ui:event.click", "target", "go")
                                  .node("play", "ui:anim.play", "clip", "slide", "=speed", 2)
                                  .node("wait", "ui:flow.wait", "=seconds", 0.25)
                                  .node("speed", "ui:anim.set-speed", "clip", "slide", "=speed", 1)
                                  .node("wait2", "ui:flow.wait", "=seconds", 0.25)
                                  .node("seek", "ui:anim.seek", "clip", "slide", "=time", 0.9)
                                  .node("stop", "ui:anim.stop", "clip", "slide", "how", "end")
                                  .node("hide", "ui:anim.set-state", "machine", "screen", "state", "hidden", "wait", true)
                                  .node("show", "ui:element.set-text", "target", "out", "=text", "hidden")
                                  .link("on_go.then", "play.exec").link("play.then", "wait.exec").link("wait.then", "speed.exec")
                                  .link("speed.then", "wait2.exec").link("wait2.then", "seek.exec").link("seek.then", "stop.exec")
                                  .link("stop.then", "hide.exec").link("hide.then", "show.exec")
                                  .build());
}

CASE(a_graph_drives_the_same_animation_as_lua) {
    ScriptRig rig(graph_stage());
    CHECK(rig.diagnostics().empty(), show(rig.diagnostics()));
    rig.click("go");
    rig.frame(0.25);
    CHECK_NEAR(50, num(rig.ui, "panel", "translate-x"), 1e-6, "speed 2, as in Lua");
    rig.frame(0.125);
    CHECK_NEAR(62.5, num(rig.ui, "panel", "translate-x"), 1e-6);
    rig.frame(0.125);
    CHECK_NEAR(100, num(rig.ui, "panel", "translate-x"), 1e-6);
    rig.frame(1.1);
    rig.frame(0);
    CHECK_EQ("hidden", rig.text("out"), "the awaited state change completed");
    CHECK_NEAR(0, num(rig.ui, "panel", "opacity"), 1e-6);
}

CASE(a_graph_stacks_an_additive_tween_like_lua) {
    const Doc doc = stage().with_graph(GraphBuilder("add")
                                           .node("on_go", "ui:event.click", "target", "go")
                                           .node("play", "ui:anim.play", "clip", "slide")
                                           .node("nudge", "ui:anim.tween", "target", "panel", "property", "translate-x", "composite", "add",
                                                 "wait", false, "=value", 6, "=duration", 0.5)
                                           .link("on_go.then", "play.exec").link("play.then", "nudge.exec")
                                           .build());
    ScriptRig rig(doc);
    CHECK(rig.diagnostics().empty(), show(rig.diagnostics()));
    rig.click("go");
    rig.frame(0.25);
    CHECK_NEAR(25 + 3, num(rig.ui, "panel", "translate-x"), 1e-6, "the same sum as the Lua test");
}

CASE(completions_from_a_reloaded_or_closed_screen_are_discarded) {
    const std::string code = R"(
            function on_open(ui)
              ui.await(ui.play("slide"))
              ui.q("#out"):setText("finished")
            end
        )";
    const Doc doc = stage().with_code(code);
    {
        ScriptRig rig(doc);
        rig.frame(0.5);
        rig.reload(doc);
        rig.frame(0.6);
        rig.frame(0);
        CHECK_EQ(1, rig.ui.active(), "on_open ran again after the reload and replays");
        CHECK_EQ("-", rig.text("out"), "the first playback's completion never reached the old task");
        rig.frame(1.0);
        rig.frame(0);
        CHECK_EQ("finished", rig.text("out"), "only the new task resumes");
    }
    ScriptRig closing(doc);
    closing.frame(0.5);
    closing.close();
    CHECK_EQ(0, closing.ui.active(), "closing stops every animation");
}

CASE(style_transitions_outlive_script_reloads) {
    const Doc base = stage(sheet("s", rule("#panel.dim", {tr("translate-y", 1)}, "translate-y", 40)));
    ScriptRig rig(base.with_code("function on_open(ui) end"));
    const Element panel = rig.el("panel");
    panel.add_class("dim");
    rig.layout();  // the transition starts at UI time 0
    rig.frame(0.5);
    rig.reload_scripts();
    rig.frame(0.25);
    CHECK_NEAR(30, num(rig.ui, "panel", "translate-y"), 1e-6, "a script reload does not touch transitions");
}
