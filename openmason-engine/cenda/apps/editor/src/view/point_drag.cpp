#include "view/point_drag.hpp"

#include <cmath>

namespace mason::editor {

std::optional<std::array<float, 2>> on_picture(const Eye& eye, const Vec3& p) {
    Vec3 seen{};
    for (std::size_t r = 0; r < 3; ++r) seen[r] = eye.view[r] * p[0] + eye.view[r + 4] * p[1] + eye.view[r + 8] * p[2] + eye.view[r + 12];
    if (seen[2] >= -1e-6f) return std::nullopt;
    return std::array{eye.width * (eye.projection[0] * seen[0] / -seen[2] + 1) / 2, eye.height * (1 - eye.projection[5] * seen[1] / -seen[2]) / 2};
}

bool PointDrag::press(const Eye& eye, float x, float y, std::span<const DragPoint> points) {
    held_.reset();
    float nearest = kReach;
    for (const DragPoint& p : points) {
        const auto at = on_picture(eye, p.at);
        const float away = at ? std::hypot((*at)[0] - x, (*at)[1] - y) : kReach;
        if (away >= nearest) continue;
        nearest = away;
        held_ = p;
    }
    return held_.has_value();
}

std::optional<Vec3> PointDrag::drag(const Eye& eye, float x, float y) {
    if (!held_) return std::nullopt;
    const Ray ray = ray_at(eye, x, y);
    const Vec3 front{eye.view[2], eye.view[6], eye.view[10]};  // toward the camera
    float slope = 0, away = 0;
    for (std::size_t i = 0; i < 3; ++i) {
        slope += ray.direction[i] * front[i];
        away += (held_->at[i] - ray.origin[i]) * front[i];
    }
    if (std::abs(slope) < 1e-6f) return std::nullopt;
    for (std::size_t i = 0; i < 3; ++i) held_->at[i] = ray.origin[i] + ray.direction[i] * (away / slope);
    return held_->at;
}

}  // namespace mason::editor
