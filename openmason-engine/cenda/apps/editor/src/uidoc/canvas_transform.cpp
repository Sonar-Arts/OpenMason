#include "uidoc/canvas_transform.hpp"

#include <algorithm>

namespace mason::editor::uidoc {

namespace {

constexpr float kSame = 1e-4f;  // a stop the zoom is at

float clamped(float zoom) { return std::clamp(zoom, CanvasTransform::kMinZoom, CanvasTransform::kMaxZoom); }

}  // namespace

void CanvasTransform::set(float zoom, float pan_x, float pan_y) {
    zoom_ = clamped(zoom);
    pan_x_ = pan_x;
    pan_y_ = pan_y;
}

void CanvasTransform::zoom_at(float zoom, float screen_x, float screen_y) {
    const float x = to_frame_x(screen_x), y = to_frame_y(screen_y);
    zoom_ = clamped(zoom);
    pan_x_ = screen_x - origin_x_ - x * zoom_;
    pan_y_ = screen_y - origin_y_ - y * zoom_;
}

float CanvasTransform::step(int direction) const {
    if (direction > 0) {
        for (const float stop : kStops) if (stop > zoom_ + kSame) return stop;
        return kMaxZoom;
    }
    for (std::size_t i = kStops.size(); i-- > 0;) if (kStops[i] < zoom_ - kSame) return kStops[i];
    return kMinZoom;
}

void CanvasTransform::fit(float x, float y, float width, float height, float view_width, float view_height, float margin, float max_zoom) {
    if (width <= 0 || height <= 0 || view_width <= 2 * margin || view_height <= 2 * margin) return;
    zoom_ = clamped(std::min({max_zoom, (view_width - 2 * margin) / width, (view_height - 2 * margin) / height}));
    pan_x_ = (view_width - width * zoom_) / 2.0f - x * zoom_;
    pan_y_ = (view_height - height * zoom_) / 2.0f - y * zoom_;
}

}  // namespace mason::editor::uidoc
