#include "fx/timeline.hpp"

#include <algorithm>
#include <cmath>

namespace mason::editor::fx {

namespace {
constexpr std::size_t kMostCycles = 256;
double period_of(const omfx::Emitter& e) { return static_cast<double>(e.duration) + static_cast<double>(e.interval); }
}  // namespace

std::vector<Cycle> cycles_of(const omfx::Emitter& e, double horizon) {
    std::vector<Cycle> out;
    const bool forever = std::isinf(e.duration);
    const int loops = forever ? 1 : e.loops;
    const double period = period_of(e), delay = static_cast<double>(e.delay);
    for (int k = 0; (loops == 0 || k < loops) && out.size() < kMostCycles; ++k) {
        const double start = delay + (k == 0 ? 0 : k * period);
        if (start >= horizon) break;
        out.push_back({k, start, forever ? horizon : std::min(horizon, start + static_cast<double>(e.duration)), e.burst > 0});
        if (!(period > 0)) break;
    }
    return out;
}

double length_of(const omfx::System& s) {
    double end = 0;
    for (const omfx::Emitter& e : s.emitters) {
        if (std::isinf(e.duration) || e.loops == 0) return std::numeric_limits<double>::infinity();
        end = std::max(end, static_cast<double>(e.delay) + (e.loops - 1) * period_of(e) + static_cast<double>(e.duration));
    }
    return end;
}

omfx::System filtered(const omfx::System& s, const std::set<std::string>& muted, const std::set<std::string>& soloed) {
    const bool solo = std::ranges::any_of(s.emitters, [&](const omfx::Emitter& e) { return soloed.contains(e.name); });
    omfx::System out = s;
    for (omfx::Emitter& e : out.emitters) {
        if (solo ? soloed.contains(e.name) : !muted.contains(e.name)) continue;
        e.burst = 0;
        e.rate_scale = 0;
    }
    return out;
}

}  // namespace mason::editor::fx
