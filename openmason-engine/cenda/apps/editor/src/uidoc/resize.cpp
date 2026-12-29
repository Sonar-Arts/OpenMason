#include "uidoc/resize.hpp"

namespace mason::editor::uidoc {

std::optional<ResizeHandle> handle_at(const Box& box, float x, float y, float radius) {
    std::optional<ResizeHandle> best;
    float nearest = radius * radius;
    for (const ResizeHandle h : kHandles) {
        if ((h.dx == 0 && box.width() < 3 * radius) || (h.dy == 0 && box.height() < 3 * radius)) continue;
        const float dx = x - h.x(box), dy = y - h.y(box), d = dx * dx + dy * dy;
        if (d > nearest) continue;
        nearest = d;
        best = h;
    }
    return best;
}

Box resized(const Box& start, ResizeHandle h, float dx, float dy) {
    Box out = start;
    if (h.dx < 0) out.l = std::min(out.r - 1, out.l + dx);
    else if (h.dx > 0) out.r = std::max(out.l + 1, out.r + dx);
    if (h.dy < 0) out.t = std::min(out.b - 1, out.t + dy);
    else if (h.dy > 0) out.b = std::max(out.t + 1, out.b + dy);
    return out;
}

ui::Value whole_pixels(float logical) { return static_cast<double>(ui::round_half_up(logical)); }

Declarations resize_style(const Box& start, const Box& end, ResizeHandle h, float scale, bool absolute, float left, float top) {
    Declarations out;
    if (h.dx != 0) {
        out.emplace_back("width", whole_pixels(std::max(1.0f, end.width() / scale)));
        if (absolute && h.dx < 0) out.emplace_back("left", whole_pixels(left + (end.l - start.l) / scale));
    }
    if (h.dy != 0) {
        out.emplace_back("height", whole_pixels(std::max(1.0f, end.height() / scale)));
        if (absolute && h.dy < 0) out.emplace_back("top", whole_pixels(top + (end.t - start.t) / scale));
    }
    return out;
}

Declarations move_style(float left, float top, float dx, float dy, float scale) {
    return {{"left", whole_pixels(left + dx / scale)}, {"top", whole_pixels(top + dy / scale)}};
}

}  // namespace mason::editor::uidoc
