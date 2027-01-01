// What an open document may cost, and whether it stays within that. Memory and the longest call are hard limits of its Lua state; Lua time a
// frame and layout time are soft: going over is a finding, never a failure. No clock in here: who drives it measures.
#pragma once

#include "style.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace mason::ui {

struct Budgets {
    enum class Kind { kMenu, kHud, kMinigame } kind = Kind::kMenu;
    double script_frame_ms = 0.5;                 // Lua time a host frame: handlers, deliveries, update(dt)
    int64_t memory_bytes = int64_t{4} << 20;      // of the Lua heap
    double deadline_ms = 50;                      // of any single call into Lua
    double layout_ms = 0.25;                      // a relayout of up to `layout_nodes` elements; larger trees scale it linearly
    int layout_nodes = 100;

    // One that is drawn every frame while the world runs pays on top of the world's frame. One with a Canvas ("ui-canvas") is a minigame,
    // wherever it is.
    static Budgets for_document(const std::vector<std::string>& features, bool every_gameplay_frame);

    double script_spike_ms() const;  // a single frame past this is a spike
    double memory_warn_bytes() const;  // before the cap, where allocating fails
    double layout_ms_for(int nodes) const;
};
const char* name(Budgets::Kind kind);  // "MENU", "HUD", "MINIGAME"

// The rules, chosen so that one pause or a warm-up never cries wolf:
// - Lua time: the mean of the window's frames is over the budget; clears below 80 % of it.
// - Spikes, which a mean hides: 3 frames of the window were past script_spike_ms; clears when none is. Both are judged from 30 frames on.
// - Memory: past 80 % of the cap; clears below 90 % of that.
// - Layout: 3 of the last 16 relayouts were over; clears when at most one is. The first one of a document or a reload is cold: noted, not judged.
// Each reports when it goes over, at most once per window.
class FrameMonitor {
public:
    enum class Metric { kScriptFrame, kScriptSpike, kMemory, kLayout };
    static constexpr std::size_t kMetrics = 4;
    static constexpr int kWindow = 120;  // frames: about two seconds

    struct Overrun {
        Metric metric;
        double value, budget;  // in the metric's unit
        std::string message;
    };
    // Times in milliseconds; those of scripts over the window.
    struct Snapshot {
        int64_t frames = 0, layouts = 0, overruns = 0, memory = 0, memory_peak = 0;  // layouts: without the cold ones
        double script_last = 0, script_mean = 0, script_max = 0, layout_last = 0, layout_max = 0, layout_cold = 0;
        int nodes = 0;
        std::vector<Metric> over;
    };

    explicit FrameMonitor(const Budgets& budgets, int window = kWindow);  // at least 30 frames

    const Budgets& budgets() const { return budgets_; }
    void scripts(int64_t nanos, int64_t memory);  // one host frame: Lua time since the last one, and its heap now
    void layout(int64_t nanos, int elements);     // one layout that ran Yoga
    void cold_start() { cold_ = true; }           // the tree was built again: the next layout is cold
    Snapshot snapshot() const;
    std::vector<Overrun> take_overruns();     // since the last call; the last 16 of them
    std::vector<Diagnostic> take_findings();  // the first overrun of each metric, for the document's own list

private:
    template <typename Message>
    void judge(Metric metric, bool is_over, bool is_clear, double value, double budget, Message&& message);  // called when it is needed

    Budgets budgets_;
    std::size_t window_, count_ = 0, at_ = 0;
    std::vector<int64_t> script_;
    int spikes_ = 0, layout_strikes_ = 0;
    std::array<bool, 16> layout_over_{};
    std::size_t layout_at_ = 0;
    bool cold_ = true;
    int64_t sum_ = 0, frames_ = 0, script_last_ = 0, memory_ = 0, memory_peak_ = 0, layouts_ = 0, layout_last_ = 0, layout_max_ = 0, layout_cold_ = 0, overruns_ = 0;
    int nodes_ = 0;
    struct State {
        bool over = false, reported = false;
        int64_t last_report = INT64_MIN / 2;
    };
    std::array<State, kMetrics> states_{};
    std::vector<Overrun> pending_;
    std::vector<Diagnostic> findings_;
};
const char* name(FrameMonitor::Metric metric);  // "SCRIPT_FRAME", ...

}  // namespace mason::ui
