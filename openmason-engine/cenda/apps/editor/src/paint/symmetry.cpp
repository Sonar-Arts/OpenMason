#include "paint/symmetry.hpp"

#include <algorithm>

namespace mason::editor::paint {
namespace {

int across(float axis, int v) { return java_round(2 * axis - static_cast<float>(v)); }

}  // namespace

std::vector<Point> mirrored(const Symmetry& s, Point p, int width, int height) {
    const int x = across(s.axis_x(width), p.x), y = across(s.axis_y(height), p.y);
    std::vector<Point> out;
    const bool sideways = (s.mode == Mirror::vertical || s.mode == Mirror::quadrant) && x != p.x;
    const bool upright = (s.mode == Mirror::horizontal || s.mode == Mirror::quadrant) && y != p.y;
    if (sideways) out.push_back({x, p.y});
    if (upright) out.push_back({p.x, y});
    if (sideways && upright) out.push_back({x, y});
    return out;
}

std::vector<std::pair<Point, Point>> mirrored(const Symmetry& s, Point from, Point to, int width, int height) {
    const float ax = s.axis_x(width), ay = s.axis_y(height);
    const Point from_x{across(ax, from.x), from.y}, to_x{across(ax, to.x), to.y}, from_y{from.x, across(ay, from.y)}, to_y{to.x, across(ay, to.y)};
    std::vector<std::pair<Point, Point>> out{{from, to}};
    const auto add = [&](Point a, Point b) {
        if (std::ranges::none_of(out, [&](const auto& l) { return (l.first == a && l.second == b) || (l.first == b && l.second == a); })) out.emplace_back(a, b);
    };
    if (s.mode == Mirror::vertical || s.mode == Mirror::quadrant) add(from_x, to_x);
    if (s.mode == Mirror::horizontal || s.mode == Mirror::quadrant) add(from_y, to_y);
    if (s.mode == Mirror::quadrant) add({from_x.x, from_y.y}, {to_x.x, to_y.y});
    out.erase(out.begin());
    return out;
}

}  // namespace mason::editor::paint
