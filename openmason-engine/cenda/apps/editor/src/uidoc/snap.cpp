#include "uidoc/snap.hpp"

#include <array>
#include <cmath>
#include <limits>

namespace mason::editor::uidoc {

namespace {

// How far one axis is moved to meet a line.
struct Axis {
    float delta = 0;
    std::optional<float> line = {};
};

std::array<float, 3> lines(const Box& b, bool x) { return x ? std::array{b.l, b.cx(), b.r} : std::array{b.t, b.cy(), b.b}; }

Axis snap_axis(std::span<const float> own, const std::vector<Box>& targets, bool x, const SnapSettings& s) {
    Axis best{std::numeric_limits<float>::max()};
    if (s.edges) {
        for (const Box& t : targets) {
            for (const float o : own) {
                for (const float line : lines(t, x)) {
                    const float d = line - o;
                    if (std::abs(d) <= s.threshold && std::abs(d) < std::abs(best.delta)) best = {d, line};
                }
            }
        }
    }
    if (best.line) return best;
    if (s.grid && s.grid_step > 0) {
        const float on_grid = ui::round_half_up(own[0] / s.grid_step) * s.grid_step;
        if (std::abs(on_grid - own[0]) <= std::max(s.threshold, s.grid_step / 2.0f)) return {on_grid - own[0]};
    }
    return {};
}

// The line from the moved box to every target that has it, too.
void add_guide(std::vector<Guide>& out, const Box& moved, const Axis& axis, const std::vector<Box>& targets, bool x) {
    if (!axis.line) return;
    const auto from = [x](const Box& b) { return x ? b.t : b.l; };
    const auto to = [x](const Box& b) { return x ? b.b : b.r; };
    Guide g{x, *axis.line, from(moved), to(moved)};
    for (const Box& t : targets) {
        if (std::ranges::none_of(lines(t, x), [&](float line) { return std::abs(line - g.at) < 0.01f; })) continue;
        g.from = std::min(g.from, from(t));
        g.to = std::max(g.to, to(t));
    }
    out.push_back(g);
}

Snapped snapped(const Box& moved, float dx, float dy, const Axis& x, const Axis& y, const std::vector<Box>& targets) {
    Snapped out{dx + x.delta, dy + y.delta, {}};
    add_guide(out.guides, moved, x, targets, true);
    add_guide(out.guides, moved, y, targets, false);
    return out;
}

}  // namespace

Snapped snap_move(const Box& moving, float dx, float dy, const std::vector<Box>& targets, const SnapSettings& s) {
    const Box at = moving.moved(dx, dy);
    const Axis x = snap_axis(lines(at, true), targets, true, s), y = snap_axis(lines(at, false), targets, false, s);
    return snapped(at.moved(x.delta, y.delta), dx, dy, x, y, targets);
}

Snapped snap_resize(const Box& start, ResizeHandle h, float dx, float dy, const std::vector<Box>& targets, const SnapSettings& s) {
    const float edge_x = (h.dx < 0 ? start.l : start.r) + dx, edge_y = (h.dy < 0 ? start.t : start.b) + dy;
    const Axis x = h.dx == 0 ? Axis{} : snap_axis({&edge_x, 1}, targets, true, s), y = h.dy == 0 ? Axis{} : snap_axis({&edge_y, 1}, targets, false, s);
    return snapped(resized(start, h, dx + x.delta, dy + y.delta), dx, dy, x, y, targets);
}

}  // namespace mason::editor::uidoc
