// The camera of the Java editor's model previews (AnimationViewport): it goes round a point that can be moved, at its own speeds,
// which no setting changes.
#pragma once

#include "view/camera.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace mason::editor {

class PreviewCamera {
public:
    static constexpr float kFov = std::numbers::pi_v<float> / 4;

    // So that this box fills the view, seen from where it is.
    void frame(const Vec3& low, const Vec3& high) {
        float size = 0;
        for (std::size_t c = 0; c < 3; ++c) {
            target_[c] = (low[c] + high[c]) / 2;
            size += (high[c] - low[c]) * (high[c] - low[c]);
        }
        distance_ = std::max(0.5f, std::max(0.2f, std::sqrt(size) / 2) / std::tan(kFov / 2) * 1.2f);
    }
    // Drags in pixels.
    void orbit(float dx, float dy) {
        yaw_ -= dx * 0.01f;
        pitch_ = std::clamp(pitch_ + dy * 0.01f, -1.45f, 1.45f);
    }
    void pan(float dx, float dy) {
        const float speed = distance_ * 0.0016f;
        target_[0] -= std::cos(yaw_) * dx * speed;
        target_[1] += dy * speed;
        target_[2] += std::sin(yaw_) * dx * speed;
    }
    void zoom(float wheel) { distance_ = std::clamp(distance_ * std::pow(0.88f, wheel), 0.2f, 80.f); }

    // Degrees. As far as the mouse gets, and nearer.
    void set_target(const Vec3& to) { target_ = to; }
    void set_distance(float to) { distance_ = std::clamp(to, 0.05f, 80.f); }
    void set_yaw(float degrees) { yaw_ = degrees * std::numbers::pi_v<float> / 180; }
    void set_pitch(float degrees) { pitch_ = std::clamp(degrees * std::numbers::pi_v<float> / 180, -1.45f, 1.45f); }
    const Vec3& target() const { return target_; }
    float distance() const { return distance_; }
    float yaw() const { return yaw_ * 180 / std::numbers::pi_v<float>; }
    float pitch() const { return pitch_ * 180 / std::numbers::pi_v<float>; }

    Vec3 position() const {
        return {target_[0] + std::sin(yaw_) * std::cos(pitch_) * distance_, target_[1] + std::sin(pitch_) * distance_,
                target_[2] + std::cos(yaw_) * std::cos(pitch_) * distance_};
    }
    Lens lens(float aspect) const {
        const Mat4 projection = perspective(kFov, aspect, 0.02f, 400);
        return {look_at(position(), target_, {0, 1, 0}), projection, projection};
    }

private:
    Vec3 target_{0, 0.9f, 0};
    float yaw_ = 210 * std::numbers::pi_v<float> / 180, pitch_ = 0.15f, distance_ = 3.5f;
};

}  // namespace mason::editor
