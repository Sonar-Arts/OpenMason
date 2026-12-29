#include "paint/transform.hpp"

#include <algorithm>
#include <cstdio>
#include <limits>
#include <numbers>

namespace mason::editor::paint {
namespace {

bool is_zero(double v) { return std::abs(v) < 1.0e-6; }

// Exact at the quarter turns.
std::pair<double, double> cos_sin(double degrees) {
    double turned = std::fmod(degrees, 360.0);
    if (turned < 0) turned += 360.0;
    if (is_zero(turned) || is_zero(turned - 360.0)) return {1.0, 0.0};
    if (is_zero(turned - 90.0)) return {0.0, 1.0};
    if (is_zero(turned - 180.0)) return {-1.0, 0.0};
    if (is_zero(turned - 270.0)) return {0.0, -1.0};
    const double angle = degrees * (std::numbers::pi / 180.0);
    return {std::cos(angle), std::sin(angle)};
}

double kept_scale(double v) { return std::copysign(std::max(std::abs(v), 0.01), v == 0.0 ? 1.0 : v); }

std::string number(const char* format, double a, double b = 0) {
    char text[96];
    std::snprintf(text, sizeof text, format, a, b);
    return text;
}

}  // namespace

Placement Placement::of(double x, double y, double scale_x, double scale_y, double degrees) {
    double turned = std::fmod(degrees, 360.0);
    if (turned > 180.0) turned -= 360.0;
    else if (turned < -180.0) turned += 360.0;
    return {x, y, kept_scale(scale_x), kept_scale(scale_y), turned};
}

bool Placement::is_identity() const { return is_zero(x) && is_zero(y) && is_zero(scale_x - 1.0) && is_zero(scale_y - 1.0) && is_zero(degrees); }

std::string Placement::describe() const {
    std::string out;
    const auto add = [&](const std::string& part) { out += (out.empty() ? "" : " - ") + part; };
    if (!is_zero(x) || !is_zero(y)) add(number("move (%.1f, %.1f)", x, y));
    if (!is_zero(scale_x - 1.0) || !is_zero(scale_y - 1.0)) add(number("scale (%.3f, %.3f)", scale_x, scale_y));
    if (!is_zero(degrees)) add(number("rotate %.1f deg", degrees));
    return out;
}

Spot to_canvas(Spot local, const Box& box, const Placement& p) {
    const double mx = box.w / 2.0, my = box.h / 2.0, x = (local.x - mx) * p.scale_x, y = (local.y - my) * p.scale_y;
    const auto [cos, sin] = cos_sin(p.degrees);
    const double turned_x = x * cos - y * sin, turned_y = x * sin + y * cos;
    return {box.x + mx + turned_x + p.x, box.y + my + turned_y + p.y};
}

Spot to_local(Spot on_canvas, const Box& box, const Placement& p) {
    const double mx = box.w / 2.0, my = box.h / 2.0;
    const double dx = on_canvas.x - (box.x + mx) - p.x, dy = on_canvas.y - (box.y + my) - p.y;
    const auto [cos, sin] = cos_sin(p.degrees);
    return {(dx * cos + dy * sin) / p.scale_x + mx, (-dx * sin + dy * cos) / p.scale_y + my};
}

Lifted Lifted::of(const Pixels& canvas, const SelectionPtr& selection) {
    Lifted l{selection, selection->bounds(), canvas.width(), canvas.height(), {}, {}, canvas.mask};
    const int w = std::max(l.bounds.w, 1), h = std::max(l.bounds.h, 1);
    l.pixels.resize(static_cast<std::size_t>(w) * static_cast<std::size_t>(h));
    l.inside.resize(l.pixels.size());
    std::size_t i = 0;
    for (int y = l.bounds.y; y < l.bounds.y + h; ++y) {
        for (int x = l.bounds.x; x < l.bounds.x + w; ++x, ++i) {
            if (selection->contains(x, y)) l.inside[i] = 1, l.pixels[i] = canvas.at(x, y);
        }
    }
    return l;
}

bool Lifted::may_show(int x, int y) const { return mask ? mask->editable(x, y) : x >= 0 && y >= 0 && x < canvas_width && y < canvas_height; }

Placed place(const Lifted& lifted, const Placement& p) {
    const Box& from = lifted.bounds;
    if (p.is_identity()) return {from, lifted.pixels, lifted.inside, static_cast<int>(std::ranges::count(lifted.inside, 1))};
    constexpr double kFar = std::numeric_limits<double>::infinity();
    double left = kFar, right = -kFar, top = kFar, bottom = -kFar;
    for (const Spot corner : {Spot{0, 0}, Spot{static_cast<double>(from.w), 0}, Spot{static_cast<double>(from.w), static_cast<double>(from.h)},
                              Spot{0, static_cast<double>(from.h)}}) {
        const Spot at = to_canvas(corner, from, p);
        left = std::min(left, at.x), right = std::max(right, at.x);
        top = std::min(top, at.y), bottom = std::max(bottom, at.y);
    }
    const auto on = [](double v, int size) { return static_cast<int>(std::clamp(v, 0.0, static_cast<double>(size - 1))); };
    const int x0 = on(std::floor(left), lifted.canvas_width), x1 = on(std::ceil(right) - 1, lifted.canvas_width);
    const int y0 = on(std::floor(top), lifted.canvas_height), y1 = on(std::ceil(bottom) - 1, lifted.canvas_height);
    const int w = x1 - x0 + 1, h = y1 - y0 + 1;
    if (w <= 0 || h <= 0) return {{x0, y0, 0, 0}, {}, {}, 0};

    Placed all{{x0, y0, w, h}, std::vector<Color>(static_cast<std::size_t>(w) * static_cast<std::size_t>(h)), {}, 0};
    all.inside.resize(all.pixels.size());
    int low_x = w, low_y = h, high_x = -1, high_y = -1;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const Spot local = to_local({x0 + x + 0.5, y0 + y + 0.5}, from, p);
            const double fx = std::floor(local.x + 1e-9), fy = std::floor(local.y + 1e-9);
            if (!(fx >= 0 && fx < from.w && fy >= 0 && fy < from.h)) continue;
            const auto source = static_cast<std::size_t>(fy) * static_cast<std::size_t>(from.w) + static_cast<std::size_t>(fx);
            if (!lifted.inside[source]) continue;
            const auto to = static_cast<std::size_t>(y * w + x);
            all.inside[to] = 1;
            all.pixels[to] = lifted.pixels[source];
            ++all.count;
            low_x = std::min(low_x, x), high_x = std::max(high_x, x);
            low_y = std::min(low_y, y), high_y = std::max(high_y, y);
        }
    }
    if (all.empty()) return {{x0, y0, 0, 0}, {}, {}, 0};
    if (low_x == 0 && low_y == 0 && high_x == w - 1 && high_y == h - 1) return all;
    Placed cut{{x0 + low_x, y0 + low_y, high_x - low_x + 1, high_y - low_y + 1}, {}, {}, all.count};
    for (int y = low_y; y <= high_y; ++y) {
        const auto row = static_cast<std::ptrdiff_t>(y) * w;
        cut.pixels.insert(cut.pixels.end(), all.pixels.begin() + row + low_x, all.pixels.begin() + row + high_x + 1);
        cut.inside.insert(cut.inside.end(), all.inside.begin() + row + low_x, all.inside.begin() + row + high_x + 1);
    }
    return cut;
}

std::array<std::array<float, 2>, 4> corners_on_screen(const Box& box, const Placement& p, const OnScreen& on) {
    const double w = box.w, h = box.h;
    return {on.of(to_canvas({0, 0}, box, p)), on.of(to_canvas({w, 0}, box, p)), on.of(to_canvas({w, h}, box, p)), on.of(to_canvas({0, h}, box, p))};
}

std::array<float, 2> grip_on_screen(Grip grip, const Box& box, const Placement& p, const OnScreen& on) {
    const auto c = corners_on_screen(box, p, on);
    const auto between = [](const std::array<float, 2>& a, const std::array<float, 2>& b) { return std::array{(a[0] + b[0]) * 0.5f, (a[1] + b[1]) * 0.5f}; };
    switch (grip) {
        case Grip::north_west: return c[0];
        case Grip::north_east: return c[1];
        case Grip::south_east: return c[2];
        case Grip::south_west: return c[3];
        case Grip::north: return between(c[0], c[1]);
        case Grip::east: return between(c[1], c[2]);
        case Grip::south: return between(c[2], c[3]);
        case Grip::west: return between(c[3], c[0]);
        case Grip::rotate: {
            auto at = between(c[0], c[1]);
            at[1] -= 30.0f;
            return at;
        }
        default: return on.of(to_canvas({box.w / 2.0, box.h / 2.0}, box, p));
    }
}

Grip grip_at(float mouse_x, float mouse_y, const Box& box, const Placement& p, const OnScreen& on) {
    Grip nearest = Grip::none;
    double best = std::numeric_limits<double>::infinity();
    for (const Grip g : kGrips) {
        const auto at = grip_on_screen(g, box, p, on);
        const double distance = std::hypot(static_cast<double>(mouse_x - at[0]), static_cast<double>(mouse_y - at[1]));
        const double reach = g == Grip::pivot ? 5.0f * 1.5 : g == Grip::rotate ? 8.0f * 0.6 : 8.0;
        if (distance <= reach && distance < best) nearest = g, best = distance;
    }
    return nearest;
}

}  // namespace mason::editor::paint
