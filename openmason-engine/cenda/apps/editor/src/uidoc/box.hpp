// A rectangle by its edges, in the device pixels a document is laid out in.
#pragma once

#include "geometry.hpp"

#include <algorithm>

namespace mason::editor::uidoc {

struct Box {
    float l = 0, t = 0, r = 0, b = 0;

    static Box of(const mason::ui::Rect& rect) { return {rect.x, rect.y, rect.right(), rect.bottom()}; }
    static Box spanning(float x0, float y0, float x1, float y1) { return {std::min(x0, x1), std::min(y0, y1), std::max(x0, x1), std::max(y0, y1)}; }

    float width() const { return r - l; }
    float height() const { return b - t; }
    float cx() const { return (l + r) / 2.0f; }
    float cy() const { return (t + b) / 2.0f; }
    Box moved(float dx, float dy) const { return {l + dx, t + dy, r + dx, b + dy}; }
    bool contains(float x, float y) const { return x >= l && x <= r && y >= t && y <= b; }
    bool intersects(const Box& o) const { return l <= o.r && o.l <= r && t <= o.b && o.t <= b; }  // touching counts
    Box united(const Box& o) const { return {std::min(l, o.l), std::min(t, o.t), std::max(r, o.r), std::max(b, o.b)}; }
    friend bool operator==(const Box&, const Box&) = default;
};

}  // namespace mason::editor::uidoc
