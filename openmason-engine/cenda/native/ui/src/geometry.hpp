// Rectangles and 2D affine transforms, in device pixels.
#pragma once

#include <algorithm>
#include <cmath>
#include <optional>

namespace mason::ui {

// Java's Math.round(float): halves up, exact for every float.
inline float round_half_up(float v) { return static_cast<float>(std::floor(static_cast<double>(v) + 0.5)); }

struct Rect {
    float x = 0, y = 0, width = 0, height = 0;

    float right() const { return x + width; }
    float bottom() const { return y + height; }
    bool empty() const { return width <= 0 || height <= 0; }
    bool contains(float px, float py) const { return px >= x && px <= x + width && py >= y && py <= y + height; }  // edges count
    friend bool operator==(const Rect&, const Rect&) = default;

    Rect united(const Rect& o) const {
        if (o.empty()) return *this;
        if (empty()) return o;
        const float nx = std::min(x, o.x), ny = std::min(y, o.y);
        return {nx, ny, std::max(right(), o.right()) - nx, std::max(bottom(), o.bottom()) - ny};
    }
    // Empty (0, 0, 0, 0) when they do not overlap.
    Rect clipped(const Rect& o) const {
        const float nx = std::max(x, o.x), ny = std::max(y, o.y);
        const float w = std::min(right(), o.right()) - nx, h = std::min(bottom(), o.bottom()) - ny;
        return w <= 0 || h <= 0 ? Rect{} : Rect{nx, ny, w, h};
    }
    Rect clipped(const std::optional<Rect>& o) const { return o ? clipped(*o) : *this; }
};

// (x, y) -> (a x + c y + tx, b x + d y + ty)
struct Transform {
    float a = 1, b = 0, c = 0, d = 1, tx = 0, ty = 0;

    static Transform translate(float x, float y) { return {1, 0, 0, 1, x, y}; }
    static Transform scale(float s) { return {s, 0, 0, s, 0, 0}; }
    static Transform rotate(float degrees) {
        const double r = static_cast<double>(degrees) * 0.017453292519943295;
        const auto cos = static_cast<float>(std::cos(r)), sin = static_cast<float>(std::sin(r));
        return {cos, sin, -sin, cos, 0, 0};
    }
    // `next` applies first.
    Transform then(const Transform& next) const {
        return {a * next.a + c * next.b, b * next.a + d * next.b, a * next.c + c * next.d, b * next.c + d * next.d,
                a * next.tx + c * next.ty + tx, b * next.tx + d * next.ty + ty};
    }
    float map_x(float x, float y) const { return a * x + c * y + tx; }
    float map_y(float x, float y) const { return b * x + d * y + ty; }
    // None when it squashes the plane.
    std::optional<Transform> inverse() const {
        const float det = a * d - b * c;
        if (det == 0 || !std::isfinite(det)) return std::nullopt;
        const float ia = d / det, ib = -b / det, ic = -c / det, id = a / det;
        return Transform{ia, ib, ic, id, -(ia * tx + ic * ty), -(ib * tx + id * ty)};
    }
    // Bounds of a transformed rect in whole pixels, outward, ignoring float noise (cos 90 is not exactly 0).
    Rect bounds(const Rect& r) const {
        const float xs[] = {r.x, r.right(), r.right(), r.x}, ys[] = {r.y, r.y, r.bottom(), r.bottom()};
        float x0 = map_x(xs[0], ys[0]), x1 = x0, y0 = map_y(xs[0], ys[0]), y1 = y0;
        for (int i = 1; i < 4; i++) {
            const float x = map_x(xs[i], ys[i]), y = map_y(xs[i], ys[i]);
            x0 = std::min(x0, x); x1 = std::max(x1, x);
            y0 = std::min(y0, y); y1 = std::max(y1, y);
        }
        const float left = std::floor(x0 + 1e-3f), top = std::floor(y0 + 1e-3f);
        return {left, top, std::ceil(x1 - 1e-3f) - left, std::ceil(y1 - 1e-3f) - top};
    }
};

}  // namespace mason::ui
