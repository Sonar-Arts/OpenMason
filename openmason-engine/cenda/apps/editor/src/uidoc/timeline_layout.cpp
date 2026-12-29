#include "uidoc/timeline_layout.hpp"

#include "geometry.hpp"

#include <algorithm>

namespace mason::editor::uidoc {

TimelineLayout::TimelineLayout(float x0, float width, float duration, float zoom, float scroll)
    : x0_(x0), width_(std::max(1.0f, width)), duration_(std::max(1e-4f, duration)) {
    length_ = duration_ / clamp_zoom(zoom);
    start_ = clamp_scroll(scroll, zoom, duration_);
}

float TimelineLayout::time_at(float x) const { return std::min(std::max(start_ + (x - x0_) / width_ * length_, 0.0f), duration_); }

float TimelineLayout::snapped(float t, float fps) { return fps <= 0 ? t : mason::ui::round_half_up(t * fps) / fps; }

float TimelineLayout::clamp_zoom(float zoom) { return std::min(std::max(zoom, kMinZoom), kMaxZoom); }

float TimelineLayout::clamp_scroll(float scroll, float zoom, float duration) {
    const float most = std::max(0.0f, duration - duration / clamp_zoom(zoom));
    return std::min(std::max(scroll, 0.0f), most);
}

float TimelineLayout::scroll_for_zoom(float anchor, float anchor_x, float x0, float width, float zoom, float duration) {
    const float part = (anchor_x - x0) / std::max(1.0f, width);
    return clamp_scroll(anchor - part * (duration / clamp_zoom(zoom)), zoom, duration);
}

}  // namespace mason::editor::uidoc
