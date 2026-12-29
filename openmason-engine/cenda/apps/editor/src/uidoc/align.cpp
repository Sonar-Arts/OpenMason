#include "uidoc/align.hpp"

#include <algorithm>
#include <cmath>

namespace mason::editor::uidoc {

namespace {

struct Offset {
    float x = 0, y = 0;
};

Offset to_line(Align how, const Box& bounds, const Box& b) {
    switch (how) {
        case Align::left: return {bounds.l - b.l, 0};
        case Align::center_x: return {bounds.cx() - b.cx(), 0};
        case Align::right: return {bounds.r - b.r, 0};
        case Align::top: return {0, bounds.t - b.t};
        case Align::center_y: return {0, bounds.cy() - b.cy()};
        case Align::bottom: return {0, bounds.b - b.b};
        default: return {};
    }
}

// Equal gaps between them.
std::vector<Offset> distributed(const std::vector<AlignItem>& items, bool x) {
    const auto start = [&](std::size_t i) { return x ? items[i].box.l : items[i].box.t; };
    const auto size = [&](std::size_t i) { return x ? items[i].box.width() : items[i].box.height(); };
    std::vector<std::size_t> order(items.size());
    for (std::size_t i = 0; i < order.size(); i++) order[i] = i;
    std::ranges::stable_sort(order, {}, start);
    float total = 0;
    for (const std::size_t i : order) total += size(i);
    const Box& last = items[order.back()].box;
    float at = start(order.front());
    const float gap = ((x ? last.r : last.b) - at - total) / static_cast<float>(items.size() - 1);
    std::vector<Offset> out(items.size());
    for (const std::size_t i : order) {
        const float d = at - start(i);
        out[i] = x ? Offset{d, 0} : Offset{0, d};
        at += size(i) + gap;
    }
    return out;
}

}  // namespace

std::vector<Placement> aligned(Align how, const std::vector<AlignItem>& items, const std::optional<Box>& parent, float scale) {
    const bool distributes = how == Align::distribute_x || how == Align::distribute_y;
    if (items.empty() || (distributes && items.size() < 3)) return {};
    std::vector<Offset> moves;
    if (distributes) {
        moves = distributed(items, how == Align::distribute_x);
    } else {
        Box bounds = items.front().box;
        if (items.size() == 1 && parent) bounds = *parent;
        else for (const AlignItem& i : items) bounds = bounds.united(i.box);
        for (const AlignItem& i : items) moves.push_back(to_line(how, bounds, i.box));
    }
    std::vector<Placement> out;
    for (std::size_t i = 0; i < items.size(); i++) {
        const Offset d = moves[i];
        if (std::abs(d.x) < 0.01f && std::abs(d.y) < 0.01f) continue;
        out.push_back({items[i].key, ui::round_half_up(items[i].left + d.x / scale), ui::round_half_up(items[i].top + d.y / scale)});
    }
    return out;
}

}  // namespace mason::editor::uidoc
