// The budgets of an open document and the rules that say when one is over, on made-up measurements: no clock, no Lua.
#include "budgets.hpp"

#include <cmath>
#include <cstdio>
#include <stdexcept>

using namespace mason::ui;
using Metric = FrameMonitor::Metric;

namespace {
int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); ++failures; } } while (0)

constexpr int64_t kMs = 1'000'000;
using Metrics = std::vector<Metric>;
bool near(double a, double b) { return std::abs(a - b) < 1e-9; }

// A menu's, over a window of 60 frames; what it reported is kept.
struct Menu {
    FrameMonitor monitor{Budgets(), 60};
    std::vector<FrameMonitor::Overrun> seen;

    void frames(int n, int64_t nanos, int64_t memory = 0) { for (int i = 0; i < n; i++) monitor.scripts(nanos, memory), listen(); }
    void layouts(int n, int64_t nanos, int elements = 46) { for (int i = 0; i < n; i++) monitor.layout(nanos, elements), listen(); }
    void listen() { for (auto& o : monitor.take_overruns()) seen.push_back(o); }
    Metrics metrics() const {
        Metrics out;
        for (const auto& o : seen) out.push_back(o.metric);
        return out;
    }
    Metrics over() const { return monitor.snapshot().over; }
};

void which_budgets() {
    const Budgets menu = Budgets::for_document({}, false), hud = Budgets::for_document({"ui-animation"}, true), game = Budgets::for_document({"ui-animation", "ui-canvas"}, true);
    CHECK(menu.kind == Budgets::Kind::kMenu && menu.script_frame_ms == 0.5 && menu.memory_bytes == 4 << 20 && menu.deadline_ms == 50 && menu.layout_ms == 0.25 && menu.layout_nodes == 100);
    CHECK(hud.kind == Budgets::Kind::kHud && hud.script_frame_ms == 0.25 && hud.memory_bytes == 2 << 20 && hud.deadline_ms == 16 && hud.layout_ms == 0.15 && near(hud.script_spike_ms(), 2));
    CHECK(game.kind == Budgets::Kind::kMinigame && game.script_frame_ms == 2 && game.memory_bytes == 32 << 20 && game.deadline_ms == 50 && game.layout_ms == 0.25);
    CHECK(near(menu.layout_ms_for(46), 0.25) && near(menu.layout_ms_for(200), 0.5));
    Budgets tiny;
    tiny.script_frame_ms = 0.1;
    CHECK(tiny.script_spike_ms() == 1);
    int refused = 0;
    tiny.memory_bytes = 0;
    try { FrameMonitor m(tiny); } catch (const std::invalid_argument&) { refused++; }
    try { FrameMonitor m(Budgets(), 29); } catch (const std::invalid_argument&) { refused++; }
    CHECK(refused == 2);
}

void script_time_is_judged_on_the_mean() {
    Menu m;
    m.frames(1, 5 * kMs);  // one hitch
    m.frames(59, kMs / 10);
    CHECK(m.seen.empty() && near(m.monitor.snapshot().script_max, 5));
    m.frames(60, kMs);
    CHECK(m.metrics() == Metrics(1, Metric::kScriptFrame) && m.over() == Metrics(1, Metric::kScriptFrame));
    CHECK(m.seen[0].budget == 0.5 && m.seen[0].value > 0.5);
    CHECK(m.seen[0].message == "Lua took 0.505 ms per frame on average over 60 frames; the budget is 0.50 ms");
}

void no_verdict_before_thirty_frames() {
    Menu m;
    m.frames(29, 10 * kMs);
    CHECK(m.seen.empty());
    m.frames(1, 10 * kMs);
    CHECK(m.metrics() == (Metrics{Metric::kScriptFrame, Metric::kScriptSpike}));
}

void stalls_are_spikes_though_the_mean_is_fine() {
    Menu m;
    for (int i = 0; i < 60; i++) m.frames(1, i % 20 == 10 ? 6 * kMs : kMs / 20);
    CHECK(m.metrics() == Metrics(1, Metric::kScriptSpike));
    CHECK(m.seen[0].message == "Lua took 6.000 ms in one frame (3 frames of the window over); the spike limit is 4.00 ms");
    m.frames(60, kMs / 20);
    CHECK(m.over().empty());
}

void one_report_until_it_is_over_again() {
    Menu m;
    m.frames(40, kMs);
    CHECK(m.seen.size() == 1);  // stays over
    m.frames(60, 0);
    CHECK(m.over().empty());
    m.frames(60, kMs);
    CHECK(m.seen.size() == 2 && m.monitor.snapshot().overruns == 2);
    const auto findings = m.monitor.take_findings();  // the document's own list has the first
    CHECK(findings.size() == 1 && findings[0].code == "BUDGET_SCRIPT_FRAME" && findings[0].message == m.seen[0].message && findings[0].severity == Diagnostic::Severity::kWarning);
    CHECK(m.monitor.take_findings().empty());
}

void memory_warns_before_the_cap() {
    const auto cap = static_cast<double>(Budgets().memory_bytes);
    const auto part = [cap](double share) { return static_cast<int64_t>(cap * share); };
    Menu m;
    m.frames(1, 0, part(0.79));
    CHECK(m.seen.empty());
    m.frames(1, 0, part(0.81));
    CHECK(m.metrics() == Metrics(1, Metric::kMemory) && m.seen[0].message == "Lua heap is 3397386 bytes, past 80 % of its 4194304 byte cap");
    m.frames(1, 0, part(0.75));
    CHECK(m.over() == Metrics(1, Metric::kMemory));  // clear below 72 %
    m.frames(1, 0, part(0.5));
    CHECK(m.over().empty() && m.monitor.snapshot().memory_peak == part(0.81) && m.monitor.snapshot().memory == part(0.5));
}

void the_first_layout_is_cold() {
    Menu m;
    m.layouts(1, 3 * kMs);
    CHECK(m.seen.empty() && near(m.monitor.snapshot().layout_cold, 3) && m.monitor.snapshot().layouts == 0);
    m.layouts(1, kMs / 20);
    m.layouts(2, kMs / 2);
    CHECK(m.seen.empty());  // two are not a trend
    m.layouts(1, kMs / 2);
    CHECK(m.metrics() == Metrics(1, Metric::kLayout) && m.monitor.snapshot().layouts == 4 && near(m.monitor.snapshot().layout_max, 0.5));
    CHECK(m.seen[0].message == "relayout took 0.500 ms for 46 elements (3+ of the last 16 over); the budget is 0.25 ms");

    Menu reloaded;
    reloaded.layouts(1, 20 * kMs);
    reloaded.layouts(3, kMs / 100);
    for (int i = 0; i < 5; i++) {
        reloaded.monitor.cold_start();
        reloaded.layouts(1, 20 * kMs);
        reloaded.layouts(1, kMs / 100);
    }
    CHECK(reloaded.seen.empty() && near(reloaded.monitor.snapshot().layout_cold, 20));
}

void layouts_near_the_limit_do_not_flap() {
    Menu m;
    m.layouts(4, kMs);
    CHECK(m.monitor.snapshot().overruns == 1);
    for (int i = 0; i < 64; i++) m.layouts(1, i % 2 == 0 ? kMs : kMs / 20);
    CHECK(m.monitor.snapshot().overruns == 1);
    m.layouts(16, kMs / 20);
    CHECK(m.over().empty());

    Menu old;  // two in sixteen never add up
    old.layouts(1, kMs);
    for (int i = 0; i < 64; i++) old.layouts(1, i % 8 == 0 ? kMs : kMs / 20);
    CHECK(old.seen.empty());

    Menu large;
    large.layouts(1, kMs, 10);
    large.layouts(3, kMs * 4 / 10, 200);
    CHECK(large.seen.empty() && large.monitor.snapshot().nodes == 200);
}
}  // namespace

int main() {
    which_budgets();
    script_time_is_judged_on_the_mean();
    no_verdict_before_thirty_frames();
    stalls_are_spikes_though_the_mean_is_fine();
    one_report_until_it_is_over_again();
    memory_warns_before_the_cap();
    the_first_layout_is_cold();
    layouts_near_the_limit_do_not_flap();
    if (failures == 0) std::puts("ui_budgets: ok");
    return failures == 0 ? 0 : 1;
}
