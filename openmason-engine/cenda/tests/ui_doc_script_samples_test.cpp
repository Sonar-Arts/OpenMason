// The shipped script samples, their repeated open/close/reload lifetime, the minigame canvas and
// per-instance script environments, and a missing shared module. Mechanical translation of the
// named Java tests; documents, steps and expected values are those of the Java tests.
#include "ui_doc_script_samples.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

using namespace doc_rig;

// What editor/fixtures.json in both samples describes. Actions are answered by drain(), as a host answers later.
struct SampleHost {
    Host host;
    std::vector<std::pair<double, Value>> open;

    SampleHost() {
        host.cell("session", type_object("hosting", "bool", "mode", "string", "online", "bool"),
                  obj("hosting", false, "mode", "SINGLEPLAYER", "online", true), {.contract = "stonebreak:session"});
        action("stonebreak:network.resync", "stonebreak:network.resync", obj("audited", 12));
        action("stonebreak:screen.pause.resume", "stonebreak:screen.pause", {});
        action("stonebreak:screen.pause.quit", "stonebreak:screen.pause", {});
    }
    void action(const std::string& id, const std::string& contract, const Value& answer) {
        host.action(id, "any", [this, answer](const Call& c) -> std::optional<Value> {
            open.emplace_back(c.token, answer);
            return std::nullopt;
        }, {.contract = contract});
    }
    void drain() { for (const auto& [token, answer] : std::exchange(open, {})) host.complete(token, answer); }
};

// --- scriptedPauseRunsOnTheEditorFixtureHost ---
CASE(scripted_pause_runs_on_the_editor_fixture_host) {
    const Doc doc = Doc::read(resource("ui/script/scripted_pause.omui"));
    SampleHost fixture;
    ScriptRig rig(doc, fixed_text(), &fixture.host);
    CHECK(rig.diagnostics().empty(), show(rig.diagnostics()));
    // Open animation: the panel fades and slides in through the host sampler.
    CHECK_NEAR(0, rig.el("panel").number("opacity", 1), 1e-6);
    rig.frame(0.175);
    const double mid = rig.el("panel").number("opacity", 1);
    CHECK(mid > 0.3 && mid < 1, "fading in: " + show(mid));
    rig.frame(0.25);
    CHECK_NEAR(1, rig.el("panel").number("opacity", 0), 1e-6);
    // Binding through the Lua converter.
    CHECK_EQ("flex", rig.el("online").keyword("display", "?"));
    // Code-behind event -> awaited host action -> label + colour tween.
    rig.click("resync");
    CHECK_EQ("Resyncing...", rig.text("status"));
    fixture.drain();
    rig.frame(0.016);
    CHECK_EQ("Audited 12 chunks (1)", rig.text("status"), show(rig.diagnostics()));
    CHECK_EQ("stonebreak:network.resync", fixture.host.calls.front().action);
    // Resume: fade out, then the host action.
    rig.click("resume");
    rig.frame(0.25);
    rig.frame(0.016);
    fixture.drain();
    CHECK_EQ("stonebreak:screen.pause.resume", fixture.host.calls.back().action);
}

// --- graphPauseRunsOnTheEditorFixtureHost ---
CASE(graph_pause_runs_on_the_editor_fixture_host) {
    const Doc doc = Doc::read(resource("ui/script/graph_pause.omui"));
    SampleHost fixture;
    ScriptRig rig(doc, fixed_text(), &fixture.host);
    CHECK(rig.diagnostics().empty(), show(rig.diagnostics()));
    CHECK_EQ(list("pause.graph.lua"), rig.modules(), "no code-behind: the graph runs alone");
    // Animation: the open event fades and slides the panel in.
    CHECK_NEAR(0, rig.el("panel").number("opacity", 1), 1e-6);
    rig.frame(0.175);
    const double mid = rig.el("panel").number("opacity", 1);
    CHECK(mid > 0.3 && mid < 1, "fading in: " + show(mid));
    rig.frame(0.25);
    CHECK_NEAR(1, rig.el("panel").number("opacity", 0), 1e-6);
    // Conditional visibility: the graph converter binds the badge, the open event shows resync.
    CHECK_EQ("flex", rig.el("online").keyword("display", "?"));
    CHECK_EQ("flex", rig.el("resync").keyword("display", "?"));
    // Navigation: focus starts on resume.
    CHECK_EQ("resume", rig.ui.focused().key());
    // An awaited action through the graph.
    rig.click("resync");
    CHECK_EQ("Resyncing...", rig.text("status"));
    fixture.drain();
    rig.frame(0.016);
    CHECK_EQ("Audited 12 chunks (1)", rig.text("status"), show(rig.diagnostics()));
    // Resume after the fade-out; quit at once.
    rig.click("resume");
    rig.frame(0.25);
    rig.frame(0.016);
    fixture.drain();
    CHECK_EQ("stonebreak:screen.pause.resume", fixture.host.calls.back().action);
    rig.click("quit");
    fixture.drain();
    CHECK_EQ("stonebreak:screen.pause.quit", fixture.host.calls.back().action);
}

static Strings resume_trace(const Doc& doc) {
    SampleHost fixture;
    Strings trace;
    {
        ScriptRig rig(doc, fixed_text(), &fixture.host);
        rig.frame(0.5);
        rig.click("resume");
        for (int i = 0; i < 16; i++) {
            rig.frame(0.02);
            fixture.drain();
            std::string calls;
            for (const Call& call : fixture.host.calls) {
                if (call.action.find("resume") != std::string::npos) calls += call.action;
            }
            const double opacity = rig.el("panel").number("opacity", -1);
            char buffer[512];
            std::snprintf(buffer, sizeof buffer, "%.4f %s", opacity, calls.c_str());
            trace.emplace_back(buffer);
        }
        CHECK(rig.diagnostics().empty(), show(rig.diagnostics()));
    }
    return trace;
}

// Graph vs handwritten Lua for one behavior: the resume handler. Both samples fade the panel
// out over 0.2 s (ease-in), await it, then request resume; frame by frame they must agree.
// --- theGraphResumeHandlerMatchesTheHandwrittenLuaOne ---
CASE(the_graph_resume_handler_matches_the_handwritten_lua_one) {
    const Strings lua = resume_trace(Doc::read(resource("ui/script/scripted_pause.omui")));
    const Strings graph = resume_trace(Doc::read(resource("ui/script/graph_pause.omui")));
    CHECK_EQ(lua, graph);
    CHECK(lua.at(lua.size() - 1).ends_with("stonebreak:screen.pause.resume"), show(lua));
}

static constexpr int CYCLES = 40;

static const std::string BUSY = R"(function on_open(ui)
  ui.watch("session.online", function(v) ui.q("#out"):setText(tostring(v)) end)
  ui.tween(ui.q("#out"), { opacity = 0.5 }, 10)
  ui.q("#go"):on("click", function()
    ui.await(ui.sleep(30))
  end)
  ui.q("#go"):on("click", function()
    ui.await(ui.action("test:net.ping", { n = 1 }))
  end)
end
)";

static Doc life_doc(const std::string& script) {
    return declared(screen("t:ui/life", root(button("go"), label("out", "idle").name("out"))).with_code(script));
}

// --- repeatedOpenAndCloseLeavesNothingBehind ---
CASE(repeated_open_and_close_leaves_nothing_behind) {
    PingHost h;
    const int baseline = h.session.subscriber_count();
    const Doc doc = life_doc(BUSY);
    for (int i = 0; i < CYCLES; i++) {
        ScriptRig rig(doc, fixed_text(), &h.host);
        rig.click("go");
        rig.frame(0.016);
        CHECK(rig.pending() > 0, "the screen really holds work while open");
        CHECK(h.session.subscriber_count() > baseline, "and really watches host data");
        rig.close();
        CHECK(rig.is_closed(), "Lua state freed");
    }
    CHECK_EQ(baseline, h.session.subscriber_count(), "no data subscription outlives its screen");
    CHECK_EQ(CYCLES, h.held.size());
}

// --- repeatedReloadKeepsOneScopeAndAFlatHeap ---
CASE(repeated_reload_keeps_one_scope_and_a_flat_heap) {
    PingHost h;
    const Doc doc = life_doc(BUSY);
    ScriptRig rig(doc, fixed_text(), &h.host);
    int subscribers = -1;
    double settled_heap = 0;
    for (int i = 0; i < CYCLES; i++) {
        rig.click("go");
        rig.frame(0.016);
        rig.reload(doc);
        rig.frame(0.016);
        if (i == 4) {
            subscribers = h.session.subscriber_count();
            settled_heap = number(rig.about("memory"));
        }
        if (i > 4) {
            CHECK_EQ(subscribers, h.session.subscriber_count(), "reload " + show(i) + " leaked a watch");
        }
    }
    CHECK_EQ(0, rig.pending(), "reload cancelled the awaits and timers of the old tree");
    const double heap = number(rig.about("memory"));
    CHECK(heap < settled_heap * 2 + (256 << 10),
          "Lua heap after " + show(CYCLES) + " reloads: " + show(heap) + " bytes (settled at " + show(settled_heap) + ")");
}

// --- thousandSpritesStayInBudgetWithoutJavaGarbage (the canvas command count only) ---
CASE(thousand_sprites_draw_every_frame) {
    const Doc doc = Doc::read(resource("ui/script/minigame.omui"));
    ScriptRig rig(doc);
    CHECK(rig.diagnostics().empty(), show(rig.diagnostics()));
    for (int i = 0; i < 3; i++) {
        rig.ui.call("scripts_update", arr(1 / 60.0));
    }
    CHECK_EQ(1000 * 7 + 200 * 6 + 7 + 6 + 7 + 8, rig.canvas("game").size(), "every sprite and tween drew this frame");
}

static std::string hex_text(std::uint32_t value) {
    char buffer[9];
    std::snprintf(buffer, sizeof buffer, "%x", static_cast<unsigned>(value));
    return buffer;
}

// --- theCanvasPaintsWhatTheScriptDrew ---
CASE(the_canvas_paints_what_the_script_drew) {
    const Doc minigame = Doc::read(resource("ui/script/minigame.omui"));
    Raster p(minigame, Context(), 800, 480);
    p.layout();
    p.ui.call("scripts_load", arr(16 << 20, 100, 0, false, false));
    p.ui.call("scripts_open");
    p.ui.frame(1 / 60.0);
    p.render();

    const Rect r = p.ui.find("game").rect();
    // The script's background rect (0x101820) fills the canvas; outside it stays black.
    const std::uint32_t inside = p.color(static_cast<int>(r.x) + 2, static_cast<int>(r.y + r.height) - 2);
    const std::uint32_t outside = p.color(static_cast<int>(r.x) - 4, static_cast<int>(r.y) + 10);
    CHECK_EQ(0x101820u, inside & 0xFFFFFFu, hex_text(inside));
    CHECK_EQ(0x000000u, outside & 0xFFFFFFu, hex_text(outside));
    int colored = 0;
    for (int y = static_cast<int>(r.y); y < static_cast<int>(std::ceil(r.y + r.height)); y += 3) {
        for (int x = static_cast<int>(r.x); x < static_cast<int>(std::ceil(r.x + r.width)); x += 3) {
            const std::uint32_t c = p.color(x, y) & 0xFFFFFFu;
            if (c != 0x101820u && c != 0u) colored++;
        }
    }
    CHECK(colored > 200, "sprites and sparkles are visible: " + show(colored) + " sampled pixels");
}

// --- perInstanceEnvironmentMemory ---
CASE(per_instance_environment_memory) {
    const int instances = 20;
    std::vector<N> kids;
    for (int i = 0; i < instances; i++) {
        kids.push_back(inst("c" + std::to_string(i), "t:ui/counter", obj()));
    }
    const Context source = fixed_text().with_component(counter_component());
    double one = 0;
    {
        ScriptRig rig(screen("t:ui/m1", root(inst("c0", "t:ui/counter", obj()))).with_code("-- screen"), source);
        one = number(rig.about("memory"));
    }
    {
        N many = root();
        many.kids(kids);
        ScriptRig rig(screen("t:ui/m20", many).with_code("-- screen"), source);
        CHECK_EQ(instances + 1, rig.modules().size());
        const double per_instance = (number(rig.about("memory")) - one) / static_cast<double>(instances - 1);
        CHECK(per_instance < 64 * 1024, "per instance " + show(per_instance) + " B");
    }
}

// --- aMissingSharedModuleIsAnErrorNamingIt ---
CASE(a_missing_shared_module_is_an_error_naming_it) {
    ScriptRig rig(pause_menu(), fixed_text().with_component(stone_button()));
    const auto d = rig.diagnostics().at(0);
    CHECK_EQ("pause.lua:2", d.chunk + ":" + std::to_string(d.line), show(d));
    CHECK(d.message.contains(COMMON_LUA_ID), d.message);
}
