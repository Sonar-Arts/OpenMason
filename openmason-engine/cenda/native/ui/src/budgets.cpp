#include "budgets.hpp"

#include <algorithm>
#include <charconv>
#include <stdexcept>
#include <utility>

namespace mason::ui {

namespace {

constexpr std::size_t kMinFrames = 30, kPending = 16;
constexpr int kStrikes = 3;

double ms(int64_t nanos) { return static_cast<double>(nanos) / 1e6; }

// Java's "%.<decimals>f" of a number that is not negative: the digits it is written with, rounded half up. printf rounds the binary value.
std::string fixed(double v, std::size_t decimals) {
    char buffer[400];
    std::string s(buffer, std::to_chars(buffer, buffer + sizeof buffer, v, std::chars_format::fixed).ptr);
    std::size_t dot = s.find('.');
    if (dot == std::string::npos) dot = s.size(), s += '.';
    s.append(decimals, '0');
    const std::size_t end = dot + 1 + decimals;
    const bool up = end < s.size() && s[end] >= '5';
    s.resize(decimals == 0 ? dot : end);
    if (!up) return s;
    for (std::size_t i = s.size(); i-- > 0;) {
        if (s[i] == '.') continue;
        if (s[i] != '9') return s[i]++, s;
        s[i] = '0';
    }
    return "1" + s;
}

}  // namespace

Budgets Budgets::for_document(const std::vector<std::string>& features, bool every_gameplay_frame) {
    if (std::ranges::find(features, "ui-canvas") != features.end()) return {Kind::kMinigame, 2.0, int64_t{32} << 20, 50, 0.25, 100};
    if (every_gameplay_frame) return {Kind::kHud, 0.25, int64_t{2} << 20, 16, 0.15, 100};
    return {};
}

double Budgets::script_spike_ms() const { return std::max(1.0, script_frame_ms * 8); }
double Budgets::memory_warn_bytes() const { return static_cast<double>(memory_bytes / 5 * 4); }
double Budgets::layout_ms_for(int nodes) const { return layout_ms * std::max(1.0, static_cast<double>(nodes) / layout_nodes); }

const char* name(Budgets::Kind kind) {
    static constexpr const char* kNames[] = {"MENU", "HUD", "MINIGAME"};
    return kNames[static_cast<int>(kind)];
}

const char* name(FrameMonitor::Metric metric) {
    static constexpr const char* kNames[] = {"SCRIPT_FRAME", "SCRIPT_SPIKE", "MEMORY", "LAYOUT"};
    return kNames[static_cast<int>(metric)];
}

FrameMonitor::FrameMonitor(const Budgets& budgets, int window) : budgets_(budgets), window_(static_cast<std::size_t>(std::max(window, 0))), script_(window_) {
    if (!(budgets.script_frame_ms > 0) || budgets.memory_bytes <= 0 || !(budgets.deadline_ms > 0) || !(budgets.layout_ms > 0) || budgets.layout_nodes <= 0) {
        throw std::invalid_argument("invalid UI budgets");
    }
    if (window_ < kMinFrames) throw std::invalid_argument("window must be at least " + std::to_string(kMinFrames) + " frames");
}

template <typename Message>
void FrameMonitor::judge(Metric metric, bool is_over, bool is_clear, double value, double budget, Message&& message) {
    State& s = states_[static_cast<std::size_t>(metric)];
    if (s.over) {
        s.over = !is_clear;
        return;
    }
    if (!is_over) return;
    s.over = true;
    overruns_++;
    if (frames_ - s.last_report < static_cast<int64_t>(window_)) return;
    s.last_report = frames_;
    if (pending_.size() == kPending) pending_.erase(pending_.begin());
    pending_.push_back({metric, value, budget, message()});
    if (!s.reported) findings_.push_back({Diagnostic::Severity::kWarning, std::string("BUDGET_") + name(metric), "", pending_.back().message});
    s.reported = true;
}

void FrameMonitor::scripts(int64_t nanos, int64_t memory) {
    const auto spiked = [this](int64_t n) { return ms(n) > budgets_.script_spike_ms() ? 1 : 0; };
    frames_++;
    script_last_ = nanos;
    if (count_ == window_) {
        sum_ -= script_[at_];
        spikes_ -= spiked(script_[at_]);
    }
    sum_ += nanos;
    spikes_ += spiked(nanos);
    script_[at_] = nanos;
    at_ = (at_ + 1) % window_;
    count_ = std::min(count_ + 1, window_);
    memory_ = memory;
    memory_peak_ = std::max(memory_peak_, memory);

    if (count_ >= kMinFrames) {
        const double mean = static_cast<double>(sum_) / static_cast<double>(count_) / 1e6, budget = budgets_.script_frame_ms, spike = budgets_.script_spike_ms();
        judge(Metric::kScriptFrame, mean > budget, mean < budget * 0.8, mean, budget, [&] {
            return "Lua took " + fixed(mean, 3) + " ms per frame on average over " + std::to_string(count_) + " frames; the budget is " + fixed(budget, 2) + " ms";
        });
        judge(Metric::kScriptSpike, spikes_ >= kStrikes, spikes_ == 0, ms(nanos), spike, [&] {
            return "Lua took " + fixed(ms(nanos), 3) + " ms in one frame (" + std::to_string(spikes_) + " frames of the window over); the spike limit is " + fixed(spike, 2) + " ms";
        });
    }
    const double used = static_cast<double>(memory), warn = budgets_.memory_warn_bytes();
    judge(Metric::kMemory, used > warn, used < warn * 0.9, used, static_cast<double>(budgets_.memory_bytes), [&] {
        return "Lua heap is " + std::to_string(memory) + " bytes, past 80 % of its " + std::to_string(budgets_.memory_bytes) + " byte cap";
    });
}

void FrameMonitor::layout(int64_t nanos, int elements) {
    nodes_ = elements;
    if (cold_) {
        cold_ = false;
        layout_cold_ = nanos;
        return;
    }
    layouts_++;
    layout_last_ = nanos;
    layout_max_ = std::max(layout_max_, nanos);
    const double budget = budgets_.layout_ms_for(elements);
    const bool is_over = ms(nanos) > budget;
    layout_strikes_ += (is_over ? 1 : 0) - (layout_over_[layout_at_] ? 1 : 0);
    layout_over_[layout_at_] = is_over;
    layout_at_ = (layout_at_ + 1) % layout_over_.size();
    judge(Metric::kLayout, layout_strikes_ >= kStrikes, layout_strikes_ <= 1, ms(nanos), budget, [&] {
        return "relayout took " + fixed(ms(nanos), 3) + " ms for " + std::to_string(elements) + " elements (3+ of the last 16 over); the budget is " + fixed(budget, 2) + " ms";
    });
}

FrameMonitor::Snapshot FrameMonitor::snapshot() const {
    Snapshot s;
    s.frames = frames_, s.layouts = layouts_, s.overruns = overruns_, s.memory = memory_, s.memory_peak = memory_peak_;
    s.script_last = ms(script_last_);
    s.script_mean = count_ == 0 ? 0 : static_cast<double>(sum_) / static_cast<double>(count_) / 1e6;
    s.script_max = ms(std::max<int64_t>(0, *std::ranges::max_element(script_)));
    s.layout_last = ms(layout_last_), s.layout_max = ms(layout_max_), s.layout_cold = ms(layout_cold_);
    s.nodes = nodes_;
    for (std::size_t i = 0; i < kMetrics; i++) if (states_[i].over) s.over.push_back(static_cast<Metric>(i));
    return s;
}

std::vector<FrameMonitor::Overrun> FrameMonitor::take_overruns() { return std::exchange(pending_, {}); }
std::vector<Diagnostic> FrameMonitor::take_findings() { return std::exchange(findings_, {}); }

}  // namespace mason::ui
