// The budgets of a document that runs: Lua time goes to its frames, its heap is read, layouts are judged, and what is over is a finding of the
// document. Budgets are absurdly tight or loose, so that no verdict depends on the machine. The rules themselves: ui_budgets_test.cpp.
#include "ui_doc_rig.hpp"

using namespace doc_rig;

static Doc doc(const std::string& lua) {
    return screen("t:ui/budget", box("root").style("width", 400).style("height", 300).kids(label("out", "0").name("out"))).with_code(lua);
}
static void monitor(ScriptRig& rig, double script_ms, double memory, double layout_ms) {
    rig.ui.call("monitor", {obj("scriptFrameMillis", script_ms, "memoryBytes", memory, "layoutMillis", layout_ms)});
}
static Value state(ScriptRig& rig) { return rig.ui.call("monitor_state"); }
static double figure(const Value& state, const char* name) { return *state.field(name)->number(); }
static std::string first_over(const Value& state) {
    const Array& over = *state.field("over")->array();
    return over.empty() ? "" : *over[0].string();
}
constexpr double LOOSE = 1e3, GIB = 1 << 30;

CASE(sustained_script_work_goes_over_the_frame_budget) {
    ScriptRig rig(doc(R"(
        local n = 0
        function update(dt)
          for i = 1, 20000 do n = n + i end
        end
    )"));
    CHECK(state(rig).is_null(), "nobody asked");
    monitor(rig, 1e-6, GIB, LOOSE);
    for (int i = 0; i < 40; i++) rig.frame(1 / 60.0);
    const Value s = state(rig);
    CHECK_EQ("SCRIPT_FRAME", first_over(s));
    CHECK(figure(s, "scriptMean") > 0, "Lua time was charged to frames");
    CHECK(s.field("overruns")->array()->at(0).string()->starts_with("Lua took "));
    CHECK(state(rig).field("overruns")->array()->empty(), "each is read once");
    CHECK(rig.ui.has("BUDGET_SCRIPT_FRAME"));
}

// Less than a millisecond: a machine that is busy can miss that.
DATA_CASE(loading_and_opening_are_not_charged_to_the_first_frame) {
    ScriptRig rig(doc(R"(
        function on_open()
          local n = 0
          for i = 1, 2000000 do n = n + i end
        end
    )"));
    monitor(rig, LOOSE, GIB, LOOSE);
    rig.frame(1 / 60.0);
    CHECK(figure(state(rig), "scriptLast") < 1);
}

CASE(a_heap_over_the_budget_is_reported) {
    ScriptRig rig(doc(R"(
        big = {}
        for i = 1, 20000 do big[i] = "entry " .. i end
    )"));
    monitor(rig, LOOSE, 64 * 1024, LOOSE);
    rig.frame(1 / 60.0);
    CHECK_EQ("MEMORY", first_over(state(rig)));
    CHECK(figure(state(rig), "memory") > 64 * 1024);
}

CASE(layouts_are_judged_after_the_cold_one) {
    ScriptRig rig(doc(R"(
        local n = 0
        function update(dt)
          n = n + 1
          ui.q("#out"):setText(string.rep("x", n % 7 + 1))
        end
    )"));
    monitor(rig, LOOSE, GIB, 1e-9);
    for (int i = 0; i < 5; i++) rig.frame(1 / 60.0);
    const Value s = state(rig);
    CHECK(figure(s, "layouts") >= 4, "each change of the text lays out");
    CHECK(figure(s, "layoutCold") > 0 || figure(s, "layoutLast") > 0);
    CHECK_EQ("LAYOUT", first_over(s));
    CHECK_EQ(2, figure(s, "nodes"));
}

CASE(a_document_without_scripts_is_monitored_too) {
    ScriptRig rig(screen("t:ui/static", box("root").style("width", 100).style("height", 50)));
    rig.ui.call("monitor");
    rig.frame(1 / 60.0);
    const Value s = state(rig);
    CHECK_EQ("MENU", *s.field("kind")->string());
    CHECK_EQ(1, figure(s, "frames"));
}
