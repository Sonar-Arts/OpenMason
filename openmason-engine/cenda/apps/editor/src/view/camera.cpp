#include "view/camera.hpp"

#include <algorithm>
#include <cmath>

namespace mason::editor {

namespace {

constexpr double kPi = 3.14159265358979323846;

float radians(float degrees) { return static_cast<float>(static_cast<double>(degrees) * (kPi / 180.0)); }
// Java computes these in double and keeps a float.
float sine(float a) { return static_cast<float>(std::sin(static_cast<double>(a))); }
float cosine(float a) { return static_cast<float>(std::cos(static_cast<double>(a))); }

float turned(float degrees) {
    while (degrees < 0) degrees += 360;
    while (degrees >= 360) degrees -= 360;
    return degrees;
}

float inverse_length(float x, float y, float z) { return 1.0f / static_cast<float>(std::sqrt(static_cast<double>(x * x + y * y + z * z))); }

Vec3 normalized(const Vec3& v) {
    const float s = inverse_length(v[0], v[1], v[2]);
    return {v[0] * s, v[1] * s, v[2] * s};
}

Vec3 cross(const Vec3& a, const Vec3& b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}

}  // namespace

Mat4 identity() { return {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}; }

Mat4 look_at(const Vec3& eye, const Vec3& target, const Vec3& up) {
    const Vec3 dir = normalized({eye[0] - target[0], eye[1] - target[1], eye[2] - target[2]});
    const Vec3 left = normalized(cross(up, dir));
    const Vec3 above = cross(dir, left);
    const auto minus_dot = [&](const Vec3& v) { return -(v[0] * eye[0] + v[1] * eye[1] + v[2] * eye[2]); };
    return {left[0], above[0], dir[0], 0, left[1], above[1], dir[1], 0, left[2], above[2], dir[2], 0,
            minus_dot(left), minus_dot(above), minus_dot(dir), 1};
}

Mat4 perspective(float fov_y, float aspect, float near_plane, float far_plane) {
    const float h = static_cast<float>(std::tan(static_cast<double>(fov_y * 0.5f)));
    Mat4 m{};
    m[0] = 1.0f / (h * aspect);
    m[5] = 1.0f / h;
    m[10] = (far_plane + near_plane) / (near_plane - far_plane);
    m[11] = -1.0f;
    m[14] = (far_plane + far_plane) * near_plane / (near_plane - far_plane);
    return m;
}

void Camera::rotate(float dx, float dy) {
    yaw_ = wanted_yaw_ = turned(wanted_yaw_ - dx * mouse_sensitivity);
    pitch_ = wanted_pitch_ = std::clamp(wanted_pitch_ - dy * mouse_sensitivity, -kMaxPitch, kMaxPitch);
}

void Camera::pan(float dx, float dy) {
    const Mat4 v = view();
    const float speed = distance_ * 0.002f * pan_sensitivity;
    for (std::size_t c = 0; c < 3; ++c) target_[c] += v[c * 4] * -dx * speed + v[c * 4 + 1] * dy * speed;
}

void Camera::zoom(float wheel) {
    const float factor = static_cast<float>(std::pow(1.08, static_cast<double>(wheel)));
    distance_ = wanted_distance_ = std::clamp(wanted_distance_ * factor, kMinDistance, kMaxDistance);
}

void Camera::reset() {
    const Camera start;
    wanted_distance_ = start.distance_;
    wanted_yaw_ = start.yaw_;
    wanted_pitch_ = start.pitch_;
    target_ = {};
}

void Camera::frame(const Vec3& low, const Vec3& high) {
    float radius = 0;
    for (std::size_t c = 0; c < 3; ++c) {
        target_[c] = (low[c] + high[c]) / 2;
        radius += (high[c] - low[c]) * (high[c] - low[c]) / 4;
    }
    radius = std::sqrt(radius);
    wanted_distance_ = std::clamp(radius * 1.15f / std::sin(radians(fov_) / 2), kMinDistance, kMaxDistance);
}

void Camera::update(float seconds) {
    const float t = std::min(1.f, 15.f * seconds);
    const auto glide = [&](float& value, float wanted, float distance) {
        value = std::abs(distance) < 0.01f ? wanted : value + distance * t;
    };
    glide(distance_, wanted_distance_, wanted_distance_ - distance_);
    glide(pitch_, wanted_pitch_, wanted_pitch_ - pitch_);
    const float turn = std::fmod(wanted_yaw_ - yaw_ + 540.f, 360.f) - 180.f;  // the short way round
    glide(yaw_, wanted_yaw_, turn);
}

void Camera::set(float distance, float pitch, float yaw, float fov) {
    distance_ = wanted_distance_ = std::clamp(distance, kMinDistance, kMaxDistance);
    pitch_ = wanted_pitch_ = std::clamp(pitch, -kMaxPitch, kMaxPitch);
    yaw_ = wanted_yaw_ = std::isfinite(yaw) ? turned(std::fmod(yaw, 360.f)) : 0.f;
    fov_ = std::clamp(fov, kMinFov, kMaxFov);
}

Vec3 Camera::position() const {
    const float azimuth = radians(yaw_), elevation = radians(pitch_);
    const float c = cosine(elevation);
    return {target_[0] + distance_ * c * sine(azimuth), target_[1] + distance_ * sine(elevation),
            target_[2] + distance_ * c * cosine(azimuth)};
}

Mat4 Camera::view() const { return look_at(position(), target_, {0, 1, 0}); }

Mat4 Camera::projection(float aspect) const {
    // A share of the distance, so that a close look is not cut open.
    return perspective(radians(fov_), aspect, std::clamp(distance_ * 0.05f, 0.001f, 0.1f), 1000.f);
}

Vec3 preview_light(const Mat4& view) {
    const Vec3 l = normalized({-0.35f, 0.6f, 0.7f});
    // The inverse of a rotation is its transpose.
    Vec3 world{};
    for (std::size_t c = 0; c < 3; ++c) world[c] = view[c * 4] * l[0] + view[c * 4 + 1] * l[1] + view[c * 4 + 2] * l[2];
    return normalized(world);
}

}  // namespace mason::editor
