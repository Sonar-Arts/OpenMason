#include "view/canvas_view.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace mason::editor {

CanvasBox CanvasBox::of(double x, double y, double width, int inputs, int outputs) {
    return {x, y, std::max(kMinWidth, width), kHeader + std::max({1, inputs, outputs}) * kRow + kFooter, inputs, outputs, false};
}

bool CanvasBox::contains(CanvasPoint p) const { return p.x >= x && p.y >= y && p.x <= x + width && p.y <= y + height; }

CanvasPoint CanvasBox::pin(bool output, int index) const {
    return {output ? x + width : x, output && output_above ? y + kHeader / 2 : y + kHeader + kRow * (index + 0.5)};
}

CanvasCurve CanvasCurve::between(CanvasPoint a, CanvasPoint b) {
    const double off = std::clamp(std::abs(b.x - a.x) * 0.5, 40.0, 220.0);
    return {{a, {a.x + off, a.y}, {b.x - off, b.y}, b}};
}

CanvasPoint CanvasCurve::at(double t) const {
    const double u = 1 - t;
    const double w[] = {u * u * u, 3 * u * u * t, 3 * u * t * t, t * t * t};
    CanvasPoint out;
    for (std::size_t i = 0; i < 4; ++i) out = {out.x + points[i].x * w[i], out.y + points[i].y * w[i]};
    return out;
}

double CanvasCurve::distance(CanvasPoint p) const {
    constexpr int pieces = 32;
    double best = std::numeric_limits<double>::max();
    CanvasPoint before = at(0);
    for (int i = 1; i <= pieces; ++i) {
        const CanvasPoint now = at(static_cast<double>(i) / pieces);
        best = std::min(best, distance_to_line(p, before, now));
        before = now;
    }
    return best;
}

double distance_to_line(CanvasPoint p, CanvasPoint a, CanvasPoint b) {
    const double dx = b.x - a.x, dy = b.y - a.y, length = dx * dx + dy * dy;
    const double t = length == 0 ? 0 : std::clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / length, 0.0, 1.0);
    return std::hypot(p.x - (a.x + t * dx), p.y - (a.y + t * dy));
}

void CanvasView::set_zoom(double zoom) { zoom_ = std::clamp(zoom, kMinZoom, kMaxZoom); }

void CanvasView::zoom_about(CanvasPoint screen, double factor) {
    const CanvasPoint there = to_canvas(screen);
    set_zoom(zoom_ * factor);
    pan_ = {screen.x - there.x * zoom_, screen.y - there.y * zoom_};
}

void CanvasView::frame(std::span<const CanvasBox> boxes, double width, double height, double most, double margin) {
    if (boxes.empty()) {
        zoom_ = 1;
        pan_ = {width / 2, height / 2};
        return;
    }
    constexpr double far = std::numeric_limits<double>::max();
    CanvasPoint low{far, far}, high{-far, -far};
    for (const CanvasBox& b : boxes) {
        low = {std::min(low.x, b.x), std::min(low.y, b.y)};
        high = {std::max(high.x, b.x + b.width), std::max(high.y, b.y + b.height)};
    }
    set_zoom(std::min({most, (width - 2 * margin) / std::max(1.0, high.x - low.x), (height - 2 * margin) / std::max(1.0, high.y - low.y)}));
    pan_ = {width / 2 - (low.x + high.x) / 2 * zoom_, height / 2 - (low.y + high.y) / 2 * zoom_};
}

int CanvasView::box_at(std::span<const CanvasBox> boxes, CanvasPoint screen) const {
    const CanvasPoint p = to_canvas(screen);
    for (std::size_t i = boxes.size(); i-- > 0;) {
        if (boxes[i].contains(p)) return static_cast<int>(i);
    }
    return -1;
}

CanvasView::Pin CanvasView::pin_at(std::span<const CanvasBox> boxes, CanvasPoint screen, double reach, bool output) const {
    const CanvasPoint p = to_canvas(screen);
    for (std::size_t i = boxes.size(); i-- > 0;) {
        for (int k = 0; k < (output ? boxes[i].outputs : boxes[i].inputs); ++k) {
            const CanvasPoint at = boxes[i].pin(output, k);
            if (std::hypot(p.x - at.x, p.y - at.y) <= reach / zoom_) return {static_cast<int>(i), output, k};
        }
    }
    return {};
}

CanvasView::Pin CanvasView::pin_at(std::span<const CanvasBox> boxes, CanvasPoint screen, double reach) const {
    const Pin in = pin_at(boxes, screen, reach, false), out = pin_at(boxes, screen, reach, true);
    return out.box >= in.box ? out : in;
}

std::vector<int> CanvasView::boxes_in(std::span<const CanvasBox> boxes, CanvasPoint corner, CanvasPoint other) const {
    const CanvasPoint a = to_canvas({std::min(corner.x, other.x), std::min(corner.y, other.y)});
    const CanvasPoint b = to_canvas({std::max(corner.x, other.x), std::max(corner.y, other.y)});
    std::vector<int> out;
    for (std::size_t i = 0; i < boxes.size(); ++i) {
        const CanvasBox& k = boxes[i];
        if (k.x <= b.x && k.x + k.width >= a.x && k.y <= b.y && k.y + k.height >= a.y) out.push_back(static_cast<int>(i));
    }
    return out;
}

int CanvasView::curve_at(std::span<const CanvasCurve> curves, CanvasPoint screen, double reach) const {
    const CanvasPoint p = to_canvas(screen);
    int best = -1;
    double nearest = reach / zoom_;
    for (std::size_t i = 0; i < curves.size(); ++i) {
        if (const double d = curves[i].distance(p); d <= nearest) {
            nearest = d;
            best = static_cast<int>(i);
        }
    }
    return best;
}

}  // namespace mason::editor
