// Lua code-behind: events, bindings, async host actions and animation on one screen; isolated component instances; signals;
// data watches; raw input; modules; and the lifetime of tasks across close, reload, world change and hot reload.
// Mechanical translation of ScriptBehaviourTest and ScriptLifetimeTest.
#include "ui_doc_script_samples.hpp"

#include <algorithm>
#include <string>

using namespace doc_rig;

static bool logged(ScriptRig& rig, const std::string& line) {
    const Strings log = rig.log();
    return std::ranges::find(log, line) != log.end();
}
static bool logged_containing(ScriptRig& rig, const std::string& part) {
    const Strings log = rig.log();
    for (const std::string& line : log) if (line.find(part) != std::string::npos) return true;
    return false;
}
static bool logged_starting(ScriptRig& rig, const std::string& prefix) {
    const Strings log = rig.log();
    for (const std::string& line : log) if (line.starts_with(prefix)) return true;
    return false;
}
static bool has_code(ScriptRig& rig, const std::string& code) {
    const Strings codes = rig.codes();
    return std::ranges::find(codes, code) != codes.end();
}

// ── acceptance: one Lua-authored screen ─────────────────────────────────

static const std::string SCREEN = R"(local M = {}
local pongs = 0

ui.converter("display_if", { result = "string", to = function(v) return v and "flex" or "none" end })

function M.on_open(ui)
  ui.q("#ping"):on("click", function()
    ui.q("#status"):setText("pinging")
    local r, err = ui.await(ui.action("test:net.ping", { n = 1 }))
    if r then
      pongs = pongs + r.pong
      ui.q("#status"):setText("pong " .. pongs)
      ui.await(ui.tween(ui.q("#status"), { opacity = 0.25 }, 0.5, "linear"))
      ui.q("#status"):addClass("faded")
    else
      ui.q("#status"):setText("failed: " .. tostring(err))
    end
  end)
end
return M
)";

static Doc screen_doc() {
    return declared(screen("t:ui/scripted", root(
                       button("ping"),
                       label("status", "idle").name("status"),
                       box("online").name("online").style("width", 50).style("height", 10)
                           .bind("style:display", "session.online", "to-target", "display_if")))
                        .with_code(SCREEN));
}

CASE(one_screen_shows_events_bindings_animation_and_an_async_action) {
    PingHost h;
    ScriptRig rig(screen_doc(), fixed_text(), &h.host);
    // Binding through a Lua converter.
    CHECK_EQ("none", rig.el("online").keyword("display", "flex"));
    h.session.set(obj("online", true));
    rig.layout();
    CHECK_EQ("flex", rig.el("online").keyword("display", "flex"));

    // Code-behind event → async host action.
    rig.click("ping");
    CHECK_EQ("pinging", rig.text("status"));
    CHECK_EQ(arr(obj("n", 1)), h.calls);
    rig.frame(0.016);
    CHECK_EQ("pinging", rig.text("status"), "nothing resumes before the result arrives");
    h.complete(0, 41);
    rig.frame(0.016);
    CHECK_EQ("pong 41", rig.text("status"), "the task resumed with the action's result");

    // Animation through the host sampler; the task resumes when the tween completes.
    rig.frame(0.25);
    const double opacity = rig.el("status").number("opacity", 1);
    CHECK(opacity < 0.75 && opacity > 0.4, "half-way: " + show(opacity));
    CHECK(!rig.el("status").has_class("faded"));
    rig.frame(0.3);
    rig.frame(0.016);
    CHECK_NEAR(0.25, rig.el("status").number("opacity", 1), 1e-6);
    CHECK(rig.el("status").has_class("faded"), "the awaiting task continued after the tween");
    CHECK(rig.diagnostics().empty(), show(rig.diagnostics()));
}

CASE(failed_actions_return_nil_and_a_message) {
    PingHost h;
    ScriptRig rig(screen_doc(), fixed_text(), &h.host);
    rig.click("ping");
    h.host.fail(h.held.at(0), "server down");
    rig.frame(0.016);
    const std::string status = rig.text("status");
    CHECK(status.starts_with("failed: ") && status.find("server down") != std::string::npos, status);
}

CASE(clips_play_and_fire_events) {
    const Clip pulse = with_events(clip("pulse", 1.0, "once",
                                        track("box", "style:opacity", key(0, 1), key(1, 0))), {{0.5, "half"}});
    const Doc doc = screen("t:ui/clip", root(box("box").name("box").style("width", 10)
                                                 .style("height", 10), label("out", "").name("out")))
                        .with_code(R"(function on_open(ui)
  local h = ui.play("pulse", { on_event = function(name) ui.q("#out"):setText(name) end })
  ui.await(h)
  ui.q("#out"):setText("done")
end
)")
                        .with_animation(pulse);
    ScriptRig rig(doc);
    rig.frame(0.25);
    CHECK_NEAR(0.75, rig.el("box").number("opacity", 1), 1e-6);
    rig.frame(0.3);
    rig.frame(0.0);
    CHECK_EQ("half", rig.text("out"));
    rig.frame(0.5);
    rig.frame(0.0);
    CHECK_EQ("done", rig.text("out"));
    CHECK_NEAR(0.0, rig.el("box").number("opacity", 1), 1e-6, "a finished clip holds");
}

// ── acceptance: isolated component instances ────────────────────────────

CASE(two_component_instances_have_isolated_state_and_lifecycles) {
    const Doc doc = screen("t:ui/counters", root(
                               inst("a", "t:ui/counter"), inst("b", "t:ui/counter"), label("total", "").name("total")))
                        .with_code(R"(local total = 0
function on_open(ui)
  for _, key in ipairs({ "a", "b" }) do
    ui.get(key):on("changed", function(args)
      total = total + 1
      ui.q("#total"):setText(key .. "=" .. args.value .. " total=" .. total)
    end)
  end
end
)");
    ScriptRig rig(doc, fixed_text().with_component(counter_component()));
    CHECK_EQ(3, rig.modules().size(), show(rig.modules()));
    rig.click("a/plus");
    rig.click("a/plus");
    rig.click("b/plus");
    CHECK_EQ("2", rig.text("a/value"));
    CHECK_EQ("1", rig.text("b/value"), "each instance counts in its own environment");
    CHECK_EQ("b=1 total=3", rig.text("total"), "signals reach the screen's handlers");
    CHECK(logged(rig, "open a") && logged(rig, "open b"), show(rig.log()));
    rig.close_scripts();
    CHECK(logged(rig, "close a") && logged(rig, "close b"), show(rig.log()));
    CHECK(rig.is_closed());
}

CASE(component_scripts_cannot_reach_outside_their_instance) {
    const Doc comp = component("t:ui/nosy", box("frame").kids(label("inner", "x")), contract({}, {}, {}))
                         .with_code(R"(function on_open(ui)
  ui.log("q=" .. tostring(ui.q("#secret")))
  local ok, err = pcall(function() return ui.get("../secret") end)
  ui.log("get=" .. tostring(ok and err))
  local ok2, err2 = pcall(function() local e = ui.root:q("#inner") return e:parent():parent():name() end)
  ui.log("parent=" .. tostring(ok2 and err2))
end
)", "nosy");
    const Doc doc = screen("t:ui/host", root(label("secret", "pin").name("secret"), inst("n", "t:ui/nosy")));
    ScriptRig rig(doc, fixed_text().with_component(comp));
    CHECK(logged(rig, "q=nil") && logged(rig, "get=nil"), show(rig.log()));
    CHECK(logged_starting(rig, "parent="), show(rig.log()));
    CHECK(!logged(rig, "parent=root"), "the parent chain stops at the instance");
}

// ── data watches, input hook, modules ───────────────────────────────────

CASE(watches_deliver_at_the_next_frame) {
    PingHost h;
    const Doc doc = declared(screen("t:ui/watch", root(label("out", "").name("out"))).with_code(R"(function on_open(ui)
  local v, state = ui.read("session.online")
  ui.q("#out"):setText(tostring(v) .. "/" .. state)
  ui.watch("session.online", function(value) ui.q("#out"):setText("now " .. tostring(value)) end)
end
)"));
    ScriptRig rig(doc, fixed_text(), &h.host);
    CHECK_EQ("false/ready", rig.text("out"));
    h.session.set(obj("online", true));
    h.session.set(obj("online", false));
    h.session.set(obj("online", true));
    rig.frame(0.016);
    CHECK_EQ("now true", rig.text("out"), "coalesced to the latest value");
}

CASE(on_input_sees_raw_input_first_and_may_consume_it) {
    const Doc doc = screen("t:ui/keys", root(label("out", "").name("out"))).with_code(R"(local seen = {}
function on_input(ev)
  if ev.type == "key-down" then
    seen[#seen + 1] = ev.key
    ui.q("#out"):setText(table.concat(seen, ","))
    return ev.key == 32
  end
end
)");
    ScriptRig rig(doc);
    CHECK(!rig.ui.key_down(65, 0, false), "not consumed");
    CHECK(rig.ui.key_down(32, 0, false), "the hook consumed space");
    CHECK_EQ("65,32", rig.text("out"));
}

CASE(require_resolves_declared_modules_only) {
    const std::string shared = "local M = {} function M.twice(x) return x * 2 end return M";
    const Doc doc = screen("t:ui/mods", root(label("out", "").name("out"))).with_code(R"(local util = require("util")
local math2 = require("t:ui/scripts/math2")
assert(require("util") == util, "modules are cached")
local ok, err = pcall(require, "t:ui/scripts/undeclared")
local ok2, err2 = pcall(require, "missing")
function on_open(ui)
  ui.q("#out"):setText(util.hello() .. " " .. math2.twice(21) .. " " .. tostring(ok) .. " "
    .. tostring(ok2))
  ui.log(err)
  ui.log(err2)
end
)")
                           .with_script("util", "return { hello = function() return 'hi' end }")
                           .with_shared("t:ui/scripts/math2", "script", shared, "UI/t/ui/scripts/math2.lua");
    const Context source = fixed_text().with_script("t:ui/scripts/math2", shared)
                                         .with_script("t:ui/scripts/undeclared", "return {}");
    ScriptRig rig(doc, source);
    CHECK_EQ("hi 42 false false", rig.text("out"), show(rig.diagnostics()));
    CHECK(logged_containing(rig, "not a declared script dependency"), show(rig.log()));
    CHECK(logged_containing(rig, "no script scripts/missing.lua"), show(rig.log()));
}

CASE(documents_without_code_behind_need_no_lua_state) {
    const Doc doc = screen("t:ui/plain", root(label("out", "x")));
    ScriptRig rig(doc);
    CHECK(!rig.about("scripted").is_true());
    rig.frame(0.016);
}

CASE(canvas_commands_land_in_the_native_buffer) {
    const Doc doc = declare(screen("t:ui/canvas", root(
                               node("game", "Canvas").name("game").style("width", 200).style("height", 100).prop("capacity", 256)))
                               .with_code(R"(local c
function on_open(ui) c = ui.q("#game"):canvas() end
function update(dt)
  c:clear()
  c:rect(1, 2, 3, 4, 0xff0000, 0.5)
  c:text("score", 10, 20)
  c:text("score", 10, 40)
end
)"), list("ui-canvas"));
    ScriptRig rig(doc);
    rig.frame(0.016);
    const Array cmds = rig.canvas("game");
    CHECK_EQ(7 + 7 + 7, cmds.size());
    CHECK_EQ(2, cmds.at(0));
    CHECK_EQ(0xff0000, cmds.at(5));
    const Value strings = item(rig.el("game").call("canvas"), 1);
    const std::size_t score = static_cast<std::size_t>(number(cmds.at(8)));
    CHECK_EQ("score", item(strings, score));
    CHECK_EQ(cmds.at(8), cmds.at(15), "a string is registered once");
    rig.frame(0.016);
    CHECK_EQ(21, rig.canvas("game").size(), "clear() resets each frame");
}

CASE(key_events_carry_their_key_to_handlers) {
    const Doc doc = declare(screen("t:ui/kh", root(
                               button("b").prop("focusable", true), label("out", "").name("out")))
                               .with_code(R"(function on_open(ui)
  local b = ui.q("#b")
  b:on("key-down", function(ev) ui.q("#out"):setText("key " .. ev.key .. " on " .. ev.target.key) ev:stop() end)
  b:focus()
end
)"), list("ui-input"));
    ScriptRig rig(doc);
    CHECK(rig.ui.key_down(66, 0, false));
    CHECK_EQ("key 66 on b", rig.text("out"));
}

// ── task lifetime: close, reload and world change ───────────────────────

static const std::string AWAITING = R"(opens = opens or 0 -- an environment global: survives hot reload
function on_open(ui)
  opens = opens + 1
  ui.log("open " .. opens)
  ui.q("#go"):on("click", function()
    local guard <close> = setmetatable({}, { __close = function() ui.log("task closed") end })
    ui.q("#out"):setText("waiting")
    local r = ui.await(ui.action("test:net.ping", { n = 7 }))
    ui.q("#out"):setText("APPLIED " .. tostring(r and r.pong))
  end)
end
)";

static Doc life_doc(const std::string& script) {
    return declared(screen("t:ui/life", root(button("go"), label("out", "idle").name("out"))).with_code(script));
}

CASE(closing_the_screen_cancels_awaiting_tasks) {
    PingHost h;
    ScriptRig rig(life_doc(AWAITING), fixed_text(), &h.host);
    rig.click("go");
    CHECK_EQ("waiting", rig.text("out"));
    CHECK_EQ(1, rig.pending());
    rig.close_scripts();
    CHECK_EQ(0, rig.pending());
    h.complete(0, 5);  // arrives after close: dropped
    CHECK_EQ("waiting", rig.text("out"));
    CHECK(logged(rig, "task closed"), "the task's <close> handlers ran: " + show(rig.log()));
    CHECK(!logged_containing(rig, "APPLIED"));
}

CASE(reload_cancels_awaiting_tasks_and_drops_their_late_results) {
    PingHost h;
    const Doc document = life_doc(AWAITING);
    ScriptRig rig(document, fixed_text(), &h.host);
    rig.click("go");
    rig.reload(document);
    CHECK(logged(rig, "task closed"), show(rig.log()));
    CHECK(logged(rig, "open 2"), "on_open ran again for the new tree, keeping env globals");
    h.complete(0, 5);
    rig.frame(0.016);
    CHECK_EQ("waiting", rig.text("out"), "the stale result never applied");
    // The reloaded handler works on the new elements.
    rig.click("go");
    h.complete(1, 9);
    rig.frame(0.016);
    CHECK_EQ("APPLIED 9", rig.text("out"));
}

CASE(leaving_the_world_cancels_awaiting_tasks) {
    PingHost h;
    ScriptRig rig(life_doc(AWAITING), fixed_text(), &h.host);
    rig.click("go");
    h.host.advance_epoch("left the world");
    rig.frame(0.016);
    CHECK(logged(rig, "task closed"), show(rig.log()));
    CHECK(has_code(rig, "TASK_CANCELLED"), show(rig.codes()));
    h.complete(0, 3);
    rig.frame(0.016);
    CHECK_EQ("waiting", rig.text("out"));
}

// UiScriptDiagnostic.headline(): the first line without its chunk:line prefix.
static std::string headline(const ScriptDiagnostic& d) {
    const std::string location = d.line > 0 ? d.chunk + ":" + std::to_string(d.line) : d.chunk;
    const std::size_t newline = d.message.find('\n');
    const std::string first = d.message.substr(0, newline);
    const std::string prefix = location + ": ";
    return d.line > 0 && first.starts_with(prefix) ? first.substr(prefix.size()) : first;
}

CASE(await_outside_a_task_is_a_clear_error) {
    PingHost h;
    ScriptRig rig(life_doc(R"(local tries = 0
function update(dt)
  tries = tries + 1
  if tries == 1 then ui.await(ui.sleep(1)) end
end
)"), fixed_text(), &h.host);
    rig.frame(0.016);
    const std::vector<ScriptDiagnostic> diagnostics = rig.diagnostics();
    CHECK(headline(diagnostics.at(0)).find("ui.await needs a task") != std::string::npos, show(diagnostics));
}

CASE(sleep_resumes_after_its_time) {
    const Doc doc = screen("t:ui/sleep", root(label("out", "").name("out"))).with_code(R"(function on_open(ui)
  ui.q("#out"):setText("a")
  ui.await(ui.sleep(0.5))
  ui.q("#out"):setText("b")
end
)");
    ScriptRig rig(doc);
    rig.frame(0.3);
    CHECK_EQ("a", rig.text("out"));
    rig.frame(0.3);
    CHECK_EQ("b", rig.text("out"));
}

// ── hot reload ──────────────────────────────────────────────────────────

static std::string version(const std::string& tag) {
    return replaced(R"(clicks = clicks or 0
function on_open(ui)
  ui.q("#go"):on("click", function()
    clicks = clicks + 1
    ui.q("#out"):setText("%s clicks=" .. clicks)
  end)
end
)", "%s", tag);
}

CASE(hot_reload_swaps_the_module_and_keeps_compatible_state) {
    ScriptRig rig(life_doc(version("v1")));
    rig.click("go");
    CHECK_EQ("v1 clicks=1", rig.text("out"));
    rig.reload(life_doc(version("v2")));
    CHECK_EQ("v1 clicks=1", rig.text("out"), "local element state survives by key");
    rig.click("go");
    CHECK_EQ("v2 clicks=2", rig.text("out"), "new code, old globals");
}

CASE(a_broken_edit_keeps_the_last_good_version_running) {
    ScriptRig rig(life_doc(version("v1")));
    rig.reload(life_doc("function on_open(ui) this is not lua"));
    CHECK(has_code(rig, "SYNTAX"), show(rig.codes()));
    rig.click("go");
    CHECK_EQ("v1 clicks=1", rig.text("out"), "the previous version re-attached to the new tree");
}

CASE(reload_adds_and_removes_component_contexts) {
    const Doc with_two = screen("t:ui/r", root(
                                    inst("a", "t:ui/counter"), inst("b", "t:ui/counter"))).with_code("-- screen");
    const Doc with_one = screen("t:ui/r", root(inst("a", "t:ui/counter"))).with_code("-- screen");
    ScriptRig rig(with_two, fixed_text().with_component(counter_component()));
    rig.click("a/plus");
    rig.reload(with_one);
    CHECK_EQ(list("main.lua", "counter.lua@a"), rig.modules());
    CHECK(logged(rig, "close b"), show(rig.log()));
    rig.click("a/plus");
    CHECK_EQ("2", rig.text("a/value"), "a's environment (and its count) survived");
}
