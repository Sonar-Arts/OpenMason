// Script sandbox, failure modes, data gates, input and metrics: a mechanical
// translation of the Java script tests. Cases covered by ui_script_test.cpp are omitted.
#include "ui_doc_script_samples.hpp"

#include <algorithm>
#include <utility>

using namespace doc_rig;

static const std::string QUIT = R"(ui.q("#quit"):on("click", function() ui.q("#closed"):setText("quit pressed") ui.close() end)
)";

static bool logged(ScriptRig& rig, const std::string& line) {
    const Strings log = rig.log();
    return std::ranges::find(log, line) != log.end();
}
static bool has_code(ScriptRig& rig, const std::string& code) {
    const Strings codes = rig.codes();
    return std::ranges::find(codes, code) != codes.end();
}
// Call sites have no Java toString in the rig; this is only for failure messages.
static std::string show(const std::vector<Call>& sites) {
    Strings descriptions;
    for (const Call& c : sites) descriptions.push_back(c.action + " " + c.origin + " " + c.element);
    return doc_rig::show(descriptions);
}

static Doc hard_doc(const std::string& script) {
    return declared(screen("t:ui/hard", root(
        button("go"), button("other"),
        box("panel").name("panel").style("width", 50).style("height", 50),
        label("out", "idle").name("out"))).with_code(script));
}

// --- ScriptSafetyTest ---

CASE(sandbox_offers_only_the_curated_libraries_and_the_ui_api) {
    const Doc doc = screen("t:ui/sandbox", root(label("out", "").name("out"))).with_code(R"(local absent = {}
  for _, name in ipairs({ "io", "os", "debug", "package", "dofile", "loadfile", "collectgarbage",
                          "__cenda_ui_factory", "__cenda_ui_dispatch", "__cenda_traceback", "__h" }) do
    if rawget(_ENV, name) ~= nil or _G[name] ~= nil then absent[#absent + 1] = "PRESENT:" .. name end
  end
  local bin = select("#", load("\27Lua")) == 2 and "binary refused" or "BINARY RAN"
  local dump = string.dump == nil and "no dump" or "DUMP"
  local java = (ui.java or ui.host or ui.gl or ui.file) == nil and "no host objects" or "HOST OBJECT"
  local req = pcall(require, "os") and "REQUIRED OS" or "require os refused"
  function on_open(ui)
    ui.q("#out"):setText(table.concat(absent, ",") .. "|" .. bin .. "|" .. dump .. "|" .. java .. "|" .. req)
  end
)");
    ScriptRig rig(doc);
    CHECK_EQ("|binary refused|no dump|no host objects|require os refused", rig.text("out"), show(rig.diagnostics()));
}

CASE(one_instance_cannot_tamper_with_anothers_api) {
    const Doc evil = component("t:ui/evil", box("frame").kids(label("x", "")), contract({})).with_code(R"(local results = {}
  results[#results + 1] = tostring(getmetatable(ui.root))
  results[#results + 1] = tostring(pcall(setmetatable, ui.root, {}))
  results[#results + 1] = tostring(pcall(function() getmetatable(ui.root).__index.setText = nil end))
  ui.root.setText = nil -- only this element object of this environment
  string.rep = nil      -- only this environment's string table
  ui.log(table.concat(results, " "))
)", "evil");
    const Doc doc = screen("t:ui/tamper", root(
        inst("e", "t:ui/evil", obj()), inst("c", "t:ui/counter", obj()))).with_code("-- screen");
    Context context = fixed_text();
    context.with_component(evil).with_component(counter_component());
    ScriptRig rig(doc, context);
    CHECK(logged(rig, "ui.Element false false"), show(rig.log()));
    rig.click("c/plus");
    CHECK_EQ("1", rig.text("c/value"), "the other instance's API is untouched");
}

CASE(binary_code_behind_is_refused) {
    const Doc doc = screen("t:ui/bin", root(label("out", "x"))).with_code("\x1b" "Lua");
    ScriptRig rig(doc);
    CHECK(has_code(rig, "BINARY_SCRIPT"), show(rig.codes()));
}

CASE(an_error_disables_only_its_handler_rolls_back_and_reports_the_line) {
    const Doc doc = two_buttons(std::string(R"(function on_open(ui)
  ui.q("#bad"):on("click", function()
    ui.q("#out"):setText("half-written")
    ui.q("#out"):addClass("broken")
    local t = nil
    return t.field -- line 6
  end)
)") + QUIT + "end");
    ScriptRig rig(doc);
    rig.click("bad");
    CHECK_EQ("start", rig.text("out"), "the failed handler's writes were rolled back");
    CHECK(!rig.el("out").has_class("broken"));
    const auto d = rig.diagnostics().at(0);
    CHECK_EQ("RUNTIME", d.code);
    CHECK_EQ("main.lua:6", d.chunk + ":" + std::to_string(d.line), show(d));
    CHECK_EQ("bad", d.element);
    CHECK(d.message.contains("stack traceback"), "with a traceback for the console");
    CHECK(has_code(rig, "HANDLER_DISABLED"));
    CHECK(rig.ui.has("SCRIPT_ERROR"), "mirrored on the instance");

    const auto before = rig.diagnostics().size();
    rig.click("bad");
    CHECK_EQ(before, rig.diagnostics().size(), "a disabled handler never runs again");
    rig.click("quit");
    CHECK_EQ("quit pressed", rig.text("closed"), "the rest of the screen still works");
}

CASE(failing_update_is_switched_off_and_other_hooks_keep_running) {
    const Doc doc = two_buttons(std::string(R"(local frames = 0
function update(dt)
  frames = frames + 1
  if frames == 3 then error("frame three") end
end
function on_open(ui)
)") + QUIT + "end");
    ScriptRig rig(doc);
    for (int i = 0; i < 6; i++) {
        rig.frame(0.016);
    }
    const Strings codes = rig.codes();
    CHECK_EQ(1, std::ranges::count(codes, "RUNTIME"), "update ran until it failed, then was disabled");
    rig.click("quit");
    CHECK_EQ("quit pressed", rig.text("closed"));
}

CASE(syntax_errors_are_reported_and_the_screen_still_opens) {
    const Doc doc = two_buttons("function on_open(ui) ui.q('#out'):setText( end");
    ScriptRig rig(doc);
    const auto d = rig.diagnostics().at(0);
    CHECK_EQ("SYNTAX", d.code);
    CHECK_EQ("main.lua:1", d.chunk + ":" + std::to_string(d.line));
    CHECK_EQ("start", rig.text("out"));
}

CASE(converters_are_pure_and_a_failing_one_is_reported_through_the_binding) {
    PingHost h;
    const Doc doc = declare(screen("t:ui/pure", root(
        box("a").style("width", 10).style("height", 10)
            .bind("style:display", "session.online", "to-target", "sneaky"))).with_code(R"(ui.converter("sneaky", { result = "string", to = function(v)
  ui.action("test:net.ping", { n = 1 }) -- refused: converters are pure
  return "flex"
end })
)"), {}, list("test:session@1", "test:net@1"));
    ScriptRig rig(doc, fixed_text(), &h.host);
    CHECK(h.calls.empty(), "the action never ran");
    CHECK_EQ("INVALID", status(rig.ui, "a", "style:display")->state);
    const auto diagnostics = rig.diagnostics();
    CHECK(diagnostics.at(0).message.contains("converters are pure"), show(diagnostics));
}

CASE(local_writes_to_a_bound_target_are_refused_with_a_message) {
    PingHost h;
    const Doc doc = declare(screen("t:ui/own", root(
        label("out", "x").name("out").bind("prop:text", "session.online", "to-target", "str"),
        label("log", "").name("log"))).with_code(R"(ui.converter("str", { result = "string", to = function(v) return tostring(v) end })
function on_open(ui)
  local ok, err = pcall(function() ui.q("#out"):setText("mine") end)
  ui.q("#log"):setText(tostring(ok) .. ": " .. tostring(err))
end
)"), {}, list("test:session@1"));
    ScriptRig rig(doc, fixed_text(), &h.host);
    CHECK_EQ("false", rig.text("out"));
    CHECK(rig.text("log").starts_with("false: main.lua:3: prop:text on out is owned by its to-target"), rig.text("log"));
}

CASE(values_from_scripts_are_type_checked_against_widgets) {
    const Doc doc = screen("t:ui/types", root(label("out", "x").name("out"),
        label("log", "").name("log"))).with_code(R"(function on_open(ui)
  local ok, err = pcall(function() ui.q("#out"):set("text", 42) end)
  local ok2, err2 = pcall(function() ui.q("#out"):set("nope", "x") end)
  ui.q("#log"):setText(tostring(err) .. " | " .. tostring(err2))
end
)");
    ScriptRig rig(doc);
    CHECK_EQ("x", rig.text("out"));
    CHECK(rig.text("log").contains("expects string") && rig.text("log").contains("no property nope"), rig.text("log"));
}

// --- ScriptHardeningTest ---

// --- world change ---

CASE(leaving_the_world_cancels_sleeps_tweens_and_watch_callbacks) {
    PingHost h;
    const Doc d = hard_doc(R"(local function guard(name)
  return setmetatable({}, { __close = function() ui.log(name .. " closed") end })
end
function on_open(ui)
  ui.async(function() local g <close> = guard("sleep") ui.await(ui.sleep(5)) ui.log("slept") end)
  ui.async(function()
    local g <close> = guard("tween")
    ui.await(ui.tween(ui.q("#panel"), { opacity = 0.2 }, 5))
    ui.log("tweened")
  end)
  ui.watch("session.online", function()
    ui.log("watch fired")
    local g <close> = guard("watch")
    ui.await(ui.sleep(5))
    ui.log("watched")
  end)
end
)");
    ScriptRig rig(d, fixed_text(), &h.host);
    h.session.set(obj("online", true));
    rig.frame(0.016);  // the watch callback starts and waits
    h.host.advance_epoch("left the world");
    rig.frame(0.016);
    const Strings closed_log = rig.log();
    CHECK(std::ranges::find(closed_log, "sleep closed") != closed_log.end()
              && std::ranges::find(closed_log, "tween closed") != closed_log.end()
              && std::ranges::find(closed_log, "watch closed") != closed_log.end(),
          show(closed_log));
    CHECK(has_code(rig, "TASK_CANCELLED"), show(rig.codes()));
    for (int i = 0; i < 10; i++) {
        rig.frame(1);
    }
    const Strings resumed_log = rig.log();
    CHECK(std::ranges::find(resumed_log, "slept") == resumed_log.end()
              && std::ranges::find(resumed_log, "tweened") == resumed_log.end()
              && std::ranges::find(resumed_log, "watched") == resumed_log.end(),
          "no cancelled task resumed in the new world: " + show(resumed_log));
    // Handlers and watches survive the world change.
    h.session.set(obj("online", false));
    rig.frame(0.016);
    const Strings watch_log = rig.log();
    CHECK_EQ(2, std::ranges::count(watch_log, "watch fired"),
             "the watch itself survives the world change: " + show(watch_log));
}

// --- journal: a failed handler releases what it started ---

CASE(a_failed_handler_releases_tweens_timers_and_handlers_it_started) {
    ScriptRig rig(hard_doc(R"(function on_open(ui)
  ui.q("#go"):on("click", function()
    ui.tween(ui.q("#panel"), { opacity = 0.2 }, 10)
    ui.q("#other"):on("click", function() ui.log("other clicked") end)
    ui.sleep(1)
    error("boom")
  end)
end
)"));
    rig.click("go");
    CHECK(has_code(rig, "RUNTIME"), show(rig.codes()));
    CHECK_EQ(0, rig.ui.active(), "the failed handler's tween was released");
    rig.frame(0.016);  // the release's own "stopped" notice drains
    CHECK_EQ(0, rig.pending(), "its timer was removed");
    rig.click("other");
    CHECK(!logged(rig, "other clicked"), "its handler registration was undone");
}

// --- isolation ---

CASE(scripts_cannot_reach_their_context_table) {
    ScriptRig rig(hard_doc(R"(local hd = ui.sleep(1)
ui.log("el=" .. tostring(rawget(ui.root, "__ctx")) .. " " .. tostring(ui.root.__ctx)
  .. " handle=" .. tostring(rawget(hd, "ctx")))
local ok = pcall(ui.seek, { token = hd.token, kind = "anim" }, 1)
ui.log("forged handle accepted=" .. tostring(ok))
)"));
    CHECK(logged(rig, "el=nil nil handle=nil"), show(rig.log()));
    CHECK(logged(rig, "forged handle accepted=false"), show(rig.log()));
}

CASE(several_tasks_may_await_one_handle) {
    ScriptRig rig(hard_doc(R"(function on_open(ui)
  local hd = ui.sleep(0.1)
  ui.async(function() ui.await(hd) ui.log("first") end)
  ui.async(function() ui.await(hd) ui.log("second") end)
end
)"));
    rig.frame(0.2);
    const Strings log = rig.log();
    CHECK(std::ranges::find(log, "first") != log.end() && std::ranges::find(log, "second") != log.end(), show(log));
}

// --- call sites (#289 AC2) ---

CASE(action_call_sites_name_the_handler_element) {
    PingHost h;
    std::vector<Call> sites;
    h.host.action("test:net.where", type_object(), [&](const Call& c) -> std::optional<Value> {
        sites.push_back(c);
        return Value();
    }, {.contract = "test:net"});
    const Doc doc = hard_doc(R"(function on_open(ui)
  ui.request("test:net.where")
  ui.q("#go"):on("click", function() ui.request("test:net.where") end)
end
)");
    ScriptRig rig(doc, fixed_text(), &h.host);
    rig.click("go");
    CHECK_EQ(2, sites.size(), show(sites));
    CHECK_EQ("script", sites.at(1).origin);
    CHECK_EQ("go", sites.at(1).element, "the element whose handler made the call");
}

CASE(graph_action_call_sites_name_the_graph_node) {
    PingHost h;
    std::vector<Call> sites;
    h.host.action("test:net.where", type_object(), [&](const Call& c) -> std::optional<Value> {
        sites.push_back(c);
        return Value();
    }, {.contract = "test:net"});
    const Value graph = GraphBuilder("g")
                            .node("click", "ui:event.click", "target", "go")
                            .node("req", "ui:action.request", "action", "test:net.where")
                            .link("click.then", "req.exec")
                            .build();
    const Doc d = hard_doc("-- graphs only").with_graph(graph);
    ScriptRig rig(d, fixed_text(), &h.host);
    CHECK(rig.diagnostics().empty(), show(rig.diagnostics()));
    rig.click("go");
    CHECK_EQ(1, sites.size(), show(sites));
    CHECK_EQ("graph", sites.at(0).origin);
    CHECK_EQ("g#req", sites.at(0).element, "the graph node that made the call");
}

// --- ScriptDataGateTest ---

static const std::string PROBE = R"(function on_open(ui)
  local v, state = ui.read("session.online")
  ui.log("declared=" .. tostring(v) .. "/" .. state)
  local ok, err = pcall(ui.read, "vitals.health")
  ui.log("read " .. tostring(ok) .. " " .. tostring(err))
  ok, err = pcall(ui.watch, "vitals.health", function() ui.log("leaked") end)
  ui.log("watch " .. tostring(ok) .. " " .. tostring(err))
  ok, err = pcall(ui.read, "vitals")
  ui.log("root " .. tostring(ok))
end
)";

static Doc probe() {
    return declared(screen("t:ui/gate", root(label("out", "").name("out"))).with_code(PROBE));
}

static void assert_refused(const Strings& log, const std::string& contract) {
    CHECK(std::ranges::find(log, "declared=false/ready") != log.end(), show(log));
    CHECK(std::ranges::any_of(log, [&](const std::string& l) {
              return l.starts_with("read false") && l.contains("CAPABILITY_MISSING") && l.contains(contract)
                     && l.contains("vitals.health");
          }), show(log));
    CHECK(std::ranges::any_of(log, [](const std::string& l) {
              return l.starts_with("watch false") && l.contains("CAPABILITY_MISSING");
          }), show(log));
    CHECK(std::ranges::find(log, "root false") != log.end(), show(log));
    CHECK(!std::ranges::any_of(log, [](const std::string& l) { return l.contains("leaked"); }), show(log));
}

CASE(a_game_host_refuses_undeclared_roots) {
    PingHost h;
    Host::Root& vitals = h.host.cell("vitals", type_object("health", "int"), obj("health", 20), {.contract = "test:vitals"});
    ScriptRig rig(probe(), fixed_text(), &h.host);
    assert_refused(rig.log(), "test:vitals");
    vitals.set(obj("health", 1));
    rig.frame(0.016);
    const Strings log = rig.log();
    CHECK(!std::ranges::any_of(log, [](const std::string& l) { return l.contains("leaked"); }), show(log));
    CHECK_EQ(0, vitals.subscriber_count());
}

CASE(an_uncaught_undeclared_read_is_a_script_error) {
    PingHost h;
    h.host.cell("vitals", type_object("health", "int"), obj("health", 20), {.contract = "test:vitals"});
    const Doc doc = declared(screen("t:ui/gate", root(label("out", "").name("out"))).with_code(R"(function on_open(ui)
  ui.q("#out"):setText(tostring(ui.read("vitals.health")))
end
)"));
    ScriptRig rig(doc, fixed_text(), &h.host);
    CHECK_EQ("", rig.text("out"), "the value never reached the screen");
    CHECK(has_code(rig, "RUNTIME"), show(rig.codes()));
    const auto diagnostics = rig.diagnostics();
    CHECK(std::ranges::any_of(diagnostics, [](const ScriptDiagnostic& d) {
              return d.message.contains("CAPABILITY_MISSING");
          }), show(diagnostics));
}

CASE(declaring_the_contract_opens_the_root) {
    Host host;
    host.cell("session", type_object("online", "bool"), obj("online", false), {.contract = "test:session"});
    host.cell("vitals", type_object("health", "int"), obj("health", 20), {.contract = "test:vitals"});
    const Doc doc = declare(screen("t:ui/gate", root(label("out", "").name("out"))).with_code(R"(function on_open(ui)
  ui.q("#out"):setText(tostring(ui.read("vitals.health")))
end
)"), {}, list("test:session@1", "test:vitals@1"));
    ScriptRig rig(doc, fixed_text(), &host);
    CHECK_EQ("20", rig.text("out"));
}

// --- ScriptKeyboardClickTest ---

CASE(scripts_hear_clicks_with_and_without_a_position) {
    const Doc doc = screen("t:ui/click", box("root").style("align-items", "flex-start").kids(
        node("ok", "Button").name("ok").style("width", 40).style("height", 60))).with_code(R"(function on_open(ui)
  ui.q("#ok"):on("click", function(e)
    ui.log(e.device .. " " .. tostring(e.x) .. " " .. tostring(e.y) .. " " .. tostring(e.lx))
  end)
end
)");
    ScriptRig rig(doc);
    rig.ui.focus(rig.el("ok"), "KEYBOARD");
    rig.ui.key_down(KEY_ENTER, 0, false);
    rig.ui.key_up(KEY_ENTER, 0);
    rig.click("ok");
    CHECK_EQ(list("keyboard nil nil nil", "mouse 20 30 20"), rig.log());
}

// --- ScriptPointerAndMetricsTest ---

static Doc pointer_doc() {
    return screen("t:ui/pointer", box("root").style("width", 400).style("height", 300)
        .style("flex-direction", "row").kids(
            box("a").name("a").style("width", 100).style("height", 100),
            box("b").name("b").style("width", 100).style("height", 100),
            label("out", "-").name("out"),
            label("m", "-").name("m"))).with_code(R"(function on_open(ui)
  local out = ui.q("#out")
  ui.q("#a"):on("pointer-down", function(e)
    out:setText(string.format("down %d held %d shift %s", e.button, e.buttons, tostring((e.mods & 1) ~= 0)))
  end)
  ui.q("#b"):on("pointer-enter", function(e)
    out:setText((e.buttons & 2) ~= 0 and "sweep" or "hover")
  end)
end
function update()
  local m = ui.metrics()
  ui.q("#m"):setText(string.format("%d %d %.2f %.2f", m.width, m.height, m.uiScale, m.scale))
end
)");
}

static std::pair<float, float> centre(ScriptRig& rig, const std::string& key) {
    const Rect r = rig.el(key).rect();
    return {r.x + r.width / 2, r.y + r.height / 2};
}

CASE(pointer_events_carry_held_buttons_and_modifiers) {
    ScriptRig rig(pointer_doc());
    const auto a = centre(rig, "a");
    const auto b = centre(rig, "b");
    rig.ui.pointer_move(a.first, a.second);
    rig.ui.pointer_down(a.first, a.second, SECONDARY, MOD_SHIFT);
    rig.frame(0);
    CHECK_EQ("down 1 held 2 shift true", rig.text("out"));

    rig.ui.pointer_move(b.first, b.second);
    rig.frame(0);
    CHECK_EQ("sweep", rig.text("out"), "entered with the right button held");

    rig.ui.pointer_up(b.first, b.second, SECONDARY, 0);
    rig.ui.pointer_move(a.first, a.second);
    rig.ui.pointer_move(b.first, b.second);
    rig.frame(0);
    CHECK_EQ("hover", rig.text("out"));
    CHECK(rig.diagnostics().empty(), show(rig.diagnostics()));
}

CASE(metrics_report_the_last_layout) {
    ScriptRig rig(pointer_doc());
    rig.ui.metrics(1280, 720, 0.75f, 2);
    rig.frame(0);
    rig.frame(0);
    CHECK_EQ("1280 720 0.75 1.50", rig.text("m"));
}
