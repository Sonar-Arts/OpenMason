#include "view/scene_space.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace mason::editor {

namespace {

constexpr float kFar = std::numeric_limits<float>::infinity();
constexpr float kFarthestDrop = 500;    // toward the horizon a small move of the mouse goes far
constexpr float kDropInFront = 12;

// Through a slab for each axis. From inside, where it leaves.
float hit(const Vec3& from, const Vec3& direction, const Box& box) {
    float in = -kFar, out = kFar;
    for (std::size_t c = 0; c < 3; ++c) {
        const float inverse = 1.0f / direction[c];
        const float a = (box.low[c] - from[c]) * inverse, b = (box.high[c] - from[c]) * inverse;
        if (std::isnan(a) || std::isnan(b)) return kFar;
        in = std::max(in, std::min(a, b));
        out = std::min(out, std::max(a, b));
        if (in > out) return kFar;
    }
    if (out < 0) return kFar;
    return in >= 0 ? in : out;
}

float determinant(const Mat4& m) {
    return m[0] * (m[5] * m[10] - m[9] * m[6]) - m[4] * (m[1] * m[10] - m[9] * m[2]) + m[8] * (m[1] * m[6] - m[5] * m[2]);
}

float snapped(float v, float step) { return step > 0 ? static_cast<float>(std::floor(static_cast<double>(v / step) + 0.5)) * step : v; }

}  // namespace

float Box::extent() const { return std::max({high[0] - low[0], high[1] - low[1], high[2] - low[2]}); }

Box box_of(const PlacedBox& p) {
    const Mat4 m = matrix_of(p.placed);
    Box out;
    for (unsigned corner = 0; corner < 8; ++corner) {
        const Vec3 at = transformed(m, {corner & 1 ? p.box.high[0] : p.box.low[0], corner & 2 ? p.box.high[1] : p.box.low[1], corner & 4 ? p.box.high[2] : p.box.low[2]});
        for (std::size_t c = 0; c < 3; ++c) {
            out.low[c] = corner ? std::min(out.low[c], at[c]) : at[c];
            out.high[c] = corner ? std::max(out.high[c], at[c]) : at[c];
        }
    }
    return out;
}

Box around(std::span<const PlacedBox> all) {
    Box out;
    bool first = true;
    for (const PlacedBox& p : all) {
        const Box b = box_of(p);
        for (std::size_t c = 0; c < 3; ++c) {
            out.low[c] = first ? b.low[c] : std::min(out.low[c], b.low[c]);
            out.high[c] = first ? b.high[c] : std::max(out.high[c], b.high[c]);
        }
        first = false;
    }
    return out;
}

BoxHit hit_box(const Ray& ray, std::span<const PlacedBox> all) {
    BoxHit best{-1, kFar};
    for (std::size_t i = 0; i < all.size(); ++i) {
        const Mat4 m = matrix_of(all[i].placed);
        if (std::abs(determinant(m)) < 1e-9f) continue;  // scaled to nothing
        const auto back = inverse_affine(m);
        if (!back) continue;
        const Vec3 from = transformed(*back, ray.origin), zero = transformed(*back, {}), tip = transformed(*back, ray.direction);
        Vec3 direction{tip[0] - zero[0], tip[1] - zero[1], tip[2] - zero[2]};
        const float length = std::hypot(direction[0], direction[1], direction[2]);
        if (length < 1e-6f) continue;
        for (float& c : direction) c /= length;
        const float t = hit(from, direction, all[i].box) / length;  // in the world's measure
        if (t < best.distance) best = {static_cast<int>(i), t};
    }
    return best.which < 0 ? BoxHit{} : best;
}

Vec3 drop_point(const Eye& eye, float x, float y) {
    const Ray ray = ray_at(eye, x, y);
    const auto at = [&](float t) { return Vec3{ray.origin[0] + ray.direction[0] * t, ray.origin[1] + ray.direction[1] * t, ray.origin[2] + ray.direction[2] * t}; };
    if (std::abs(ray.direction[1]) >= 0.0001f) {
        const float t = -ray.origin[1] / ray.direction[1];
        if (t > 0 && t < kFarthestDrop) return at(t);
    }
    Vec3 out = at(kDropInFront);
    out[1] = 0;
    return out;
}

Vec3 snapped_on_ground(Vec3 p, float step) { return {snapped(p[0], step), p[1], snapped(p[2], step)}; }

Transform following(const Transform& start, const Transform& from, const Transform& to) {
    Transform out = start;
    for (std::size_t c = 0; c < 3; ++c) {
        out.position[c] = start.position[c] + (to.position[c] - from.position[c]);
        out.rotation[c] = start.rotation[c] + (to.rotation[c] - from.rotation[c]);
        out.scale[c] = start.scale[c] * (std::abs(from.scale[c]) < 1e-6f ? 1.0f : to.scale[c] / from.scale[c]);
    }
    return out;
}

cenda::omformat::omsc::Camera camera_state(const Camera& c) {
    return {c.mode() == Camera::Mode::walk ? "FIRST_PERSON" : "ARCBALL", c.distance(), c.pitch(), c.yaw(), c.fov(), c.target()};
}

void set_camera(Camera& c, const cenda::omformat::omsc::Camera& state) {
    c.set_mode(state.mode == "FIRST_PERSON" ? Camera::Mode::walk : Camera::Mode::orbit);
    // Somebody who walks is not at the place that was looked at: where they were is not in the file.
    if (c.mode() == Camera::Mode::orbit) c.set_target(state.target);
    c.set(state.distance, state.pitch, state.yaw, state.fov > 0 ? state.fov : c.fov());
}

}  // namespace mason::editor
