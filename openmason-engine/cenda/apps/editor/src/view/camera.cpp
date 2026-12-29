#include "view/camera.hpp"

#include <algorithm>
#include <cmath>

namespace mason::editor {

namespace {

constexpr double kPi = 3.14159265358979323846;

float radians(float degrees) { return static_cast<float>(static_cast<double>(degrees) * (kPi / 180.0)); }
// Java computes these in double and keeps a float.
double sine_double(float a) { return std::sin(static_cast<double>(a)); }
double cosine_double(float a) { return std::cos(static_cast<double>(a)); }
float sine(float a) { return static_cast<float>(sine_double(a)); }
float cosine(float a) { return static_cast<float>(cosine_double(a)); }

float turned(float degrees) {
    while (degrees < 0) degrees += 360;
    while (degrees >= 360) degrees -= 360;
    return degrees;
}

float length(float x, float y, float z) { return static_cast<float>(std::sqrt(static_cast<double>(x * x + y * y + z * z))); }
float inverse_length(float x, float y, float z) { return 1.0f / length(x, y, z); }

Vec3 normalized(const Vec3& v) {
    const float s = inverse_length(v[0], v[1], v[2]);
    return {v[0] * s, v[1] * s, v[2] * s};
}

Vec3 cross(const Vec3& a, const Vec3& b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}

Vec3 walk_direction(float yaw, float pitch) {
    const float yaw_rad = radians(yaw), pitch_rad = radians(pitch);
    const double cos_pitch = cosine_double(pitch_rad);
    // Java multiplies the double trigonometric values, then rounds each product to float.
    return normalized({static_cast<float>(cosine_double(yaw_rad) * cos_pitch), static_cast<float>(sine_double(pitch_rad)),
                       static_cast<float>(sine_double(yaw_rad) * cos_pitch)});
}

float lerp_angle(float from, float to, float t) {
    float difference = to - from;
    if (difference > 180.f) difference -= 360.f;
    else if (difference < -180.f) difference += 360.f;
    return turned(from + difference * t);
}

}  // namespace

Mat4 identity() { return {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}; }

Mat4 product(const Mat4& a, const Mat4& b) {
    Mat4 out{};
    for (std::size_t c = 0; c < 4; ++c) {
        for (std::size_t r = 0; r < 4; ++r) {
            for (std::size_t k = 0; k < 4; ++k) out[c * 4 + r] += a[k * 4 + r] * b[c * 4 + k];
        }
    }
    return out;
}

std::optional<Mat4> inverse_affine(const Mat4& m) {
    const float a = m[0], b = m[4], c = m[8];
    const float d = m[1], e = m[5], f = m[9];
    const float g = m[2], h = m[6], i = m[10];
    const float determinant = a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g);
    if (determinant == 0.0f || !std::isfinite(determinant)) return std::nullopt;
    const float inverse = 1.0f / determinant;
    Mat4 out{};
    out[0] = (e * i - f * h) * inverse;
    out[4] = (c * h - b * i) * inverse;
    out[8] = (b * f - c * e) * inverse;
    out[1] = (f * g - d * i) * inverse;
    out[5] = (a * i - c * g) * inverse;
    out[9] = (c * d - a * f) * inverse;
    out[2] = (d * h - e * g) * inverse;
    out[6] = (b * g - a * h) * inverse;
    out[10] = (a * e - b * d) * inverse;
    out[12] = -(out[0] * m[12] + (out[4] * m[13] + out[8] * m[14]));
    out[13] = -(out[1] * m[12] + (out[5] * m[13] + out[9] * m[14]));
    out[14] = -(out[2] * m[12] + (out[6] * m[13] + out[10] * m[14]));
    out[15] = 1.0f;
    return out;
}
Vec3 transformed(const Mat4& m, const Vec3& p) {
    Vec3 out{};
    for (std::size_t r = 0; r < 3; ++r) out[r] = m[r] * p[0] + m[4 + r] * p[1] + m[8 + r] * p[2] + m[12 + r];
    return out;
}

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
    if (mode_ == Mode::walk) {
        walk_.wanted_yaw = walk_.yaw = turned(walk_.wanted_yaw + dx * mouse_sensitivity);
        walk_.wanted_pitch = walk_.pitch = std::clamp(walk_.wanted_pitch + dy * mouse_sensitivity, -kMaxPitch, kMaxPitch);
        return;
    }
    yaw_ = wanted_yaw_ = turned(wanted_yaw_ - dx * mouse_sensitivity);
    pitch_ = wanted_pitch_ = std::clamp(wanted_pitch_ - dy * mouse_sensitivity, -kMaxPitch, kMaxPitch);
}

void Camera::pan(float dx, float dy) {
    if (mode_ == Mode::walk) return;
    const Mat4 v = view();
    const float speed = distance_ * 0.002f * pan_sensitivity;
    for (std::size_t c = 0; c < 3; ++c) target_[c] += v[c * 4] * -dx * speed + v[c * 4 + 1] * dy * speed;
}

void Camera::zoom(float wheel) {
    if (mode_ == Mode::walk) {
        walk_.speed = std::clamp(walk_.speed - wheel * 0.25f, 1.f, 50.f);
        return;
    }
    const float factor = static_cast<float>(std::pow(1.08, static_cast<double>(wheel)));
    distance_ = wanted_distance_ = std::clamp(wanted_distance_ * factor, kMinDistance, kMaxDistance);
}

void Camera::reset() {
    if (mode_ == Mode::walk) {
        const WalkState start;
        walk_.wanted_position = start.position;
        walk_.wanted_yaw = start.yaw;
        walk_.wanted_pitch = start.pitch;
        return;
    }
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

void Camera::walk(float forward, float right, float up) {
    if (mode_ != Mode::walk) return;
    const Vec3 direction = walk_direction(walk_.yaw, walk_.pitch);
    const auto add = [&](const Vec3& v, float amount) {
        const float scale = amount * walk_.speed;
        for (std::size_t c = 0; c < 3; ++c) walk_.wanted_position[c] += v[c] * scale;
    };
    add(direction, forward);
    add(normalized(cross(direction, {0, 1, 0})), right);
    add({0, 1, 0}, up);
}

void Camera::update(float seconds) {
    if (mode_ == Mode::walk) {
        const float t = std::min(1.f, 15.f * seconds);  // Java lets the position overshoot in a slow frame
        const Vec3 delta{walk_.wanted_position[0] - walk_.position[0], walk_.wanted_position[1] - walk_.position[1],
                         walk_.wanted_position[2] - walk_.position[2]};
        if (!(length(delta[0], delta[1], delta[2]) < 0.01f)) {
            for (std::size_t c = 0; c < 3; ++c) walk_.position[c] = delta[c] * t + walk_.position[c];
        }
        if (!(std::abs(walk_.yaw - walk_.wanted_yaw) < 0.1f)) walk_.yaw = lerp_angle(walk_.yaw, walk_.wanted_yaw, t);
        if (!(std::abs(walk_.pitch - walk_.wanted_pitch) < 0.1f)) {
            walk_.pitch = walk_.pitch + (walk_.wanted_pitch - walk_.pitch) * t;
        }
        return;
    }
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
    if (mode_ == Mode::walk) return walk_.position;
    const float azimuth = radians(yaw_), elevation = radians(pitch_);
    const float c = cosine(elevation);
    return {target_[0] + distance_ * c * sine(azimuth), target_[1] + distance_ * sine(elevation),
            target_[2] + distance_ * c * cosine(azimuth)};
}

Vec3 Camera::target() const {
    if (mode_ == Mode::orbit) return target_;
    const Vec3 direction = walk_direction(walk_.yaw, walk_.pitch);
    return {walk_.position[0] + direction[0], walk_.position[1] + direction[1], walk_.position[2] + direction[2]};
}

Mat4 Camera::view() const { return look_at(position(), target(), {0, 1, 0}); }

Mat4 Camera::projection(float aspect) const {
    const float near_plane = mode_ == Mode::walk ? 0.1f : std::clamp(distance_ * 0.05f, 0.001f, 0.1f);
    // In orbit, a share of the distance keeps a close look from being cut open.
    return perspective(radians(fov_), aspect, near_plane, 1000.f);
}

Vec3 preview_light(const Mat4& view) {
    const Vec3 l = normalized({-0.35f, 0.6f, 0.7f});
    // The inverse of a rotation is its transpose.
    Vec3 world{};
    for (std::size_t c = 0; c < 3; ++c) world[c] = view[c * 4] * l[0] + view[c * 4 + 1] * l[1] + view[c * 4 + 2] * l[2];
    return normalized(world);
}

}  // namespace mason::editor
