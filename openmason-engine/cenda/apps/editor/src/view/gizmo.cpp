#include "view/gizmo.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numbers>
#include <vector>

namespace mason::editor {

namespace {

using Handle = Gizmo::Handle;
using Vec4 = std::array<float, 4>;

constexpr float kFar = std::numeric_limits<float>::infinity();
constexpr float kArrow = 1.5f, kPlane = 0.2f, kPlaneOffset = 0.01f, kRing = 1, kBox = 0.15f, kCenterBox = 0.2f;
constexpr float kBlocksPerPixel = 0.01f;

// --- As JOML computes them ---

float inverse_root(float v) { return 1.0f / static_cast<float>(std::sqrt(static_cast<double>(v))); }
float dot(const Vec3& a, const Vec3& b) { return a[0] * b[0] + (a[1] * b[1] + a[2] * b[2]); }
Vec3 minus(const Vec3& a, const Vec3& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
Vec3 along(const Vec3& from, const Vec3& d, float t) { return {from[0] + d[0] * t, from[1] + d[1] * t, from[2] + d[2] * t}; }
Vec3 unit(const Vec3& v) {
    const float s = inverse_root(v[0] * v[0] + (v[1] * v[1] + v[2] * v[2]));
    return {v[0] * s, v[1] * s, v[2] * s};
}
Vec3 cross(const Vec3& a, const Vec3& b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}
Vec4 times(const Mat4& m, const Vec4& v) {
    Vec4 out;
    for (std::size_t r = 0; r < 4; ++r) out[r] = m[r] * v[0] + (m[r + 4] * v[1] + (m[r + 8] * v[2] + m[r + 12] * v[3]));
    return out;
}
Mat4 inverse_perspective(const Mat4& m) {
    const float a = 1.0f / (m[0] * m[5]), l = -1.0f / (m[11] * m[14]);
    return {m[5] * a, 0, 0, 0, 0, m[0] * a, 0, 0, 0, 0, 0, -m[11] * l, 0, 0, -m[14] * l, m[10] * l};
}
// Of a rotation and a move.
Mat4 inverse_rigid(const Mat4& m) {
    const auto moved = [&](std::size_t c) { return -(m[c] * m[12] + m[c + 1] * m[13] + m[c + 2] * m[14]); };
    return {m[0], m[4], m[8], 0, m[1], m[5], m[9], 0, m[2], m[6], m[10], 0, moved(0), moved(4), moved(8), 1};
}
// Java's Math.round: halves go up.
float snapped(float v, float step) {
    return step > 0 ? static_cast<float>(std::floor(static_cast<double>(v / step) + 0.5)) * step : v;
}

// --- Handles ---

Vec3 axis_of(Handle h) { return {h == Handle::x ? 1.f : 0.f, h == Handle::y ? 1.f : 0.f, h == Handle::z ? 1.f : 0.f}; }
bool is_axis(Handle h) { return h == Handle::x || h == Handle::y || h == Handle::z; }
std::pair<Handle, Handle> axes_of(Handle plane) {
    return {plane == Handle::yz ? Handle::y : Handle::x, plane == Handle::xy ? Handle::y : Handle::z};
}
constexpr Handle kAxes[] = {Handle::x, Handle::y, Handle::z}, kPlanes[] = {Handle::xy, Handle::xz, Handle::yz};

float hit_plane(const Ray& ray, const Vec3& point, const Vec3& normal) {
    const float slope = dot(normal, ray.direction);
    if (std::abs(slope) < 0.0001f) return kFar;
    const float t = dot(minus(point, ray.origin), normal) / slope;
    return t >= 0 ? t : kFar;
}

float hit_sphere(const Ray& ray, const Vec3& center, float radius) {
    const Vec3 from = minus(ray.origin, center);
    const float a = dot(ray.direction, ray.direction), b = 2.0f * dot(from, ray.direction), c = dot(from, from) - radius * radius;
    const float d = b * b - 4 * a * c;
    if (d < 0) return kFar;
    const float root = static_cast<float>(std::sqrt(static_cast<double>(d)));
    const float in = (-b - root) / (2.0f * a), out = (-b + root) / (2.0f * a);
    return in > 0 ? in : out > 0 ? out : kFar;
}

float hit_ring(const Ray& ray, const Vec3& center, const Vec3& normal, float radius) {
    const float t = hit_plane(ray, center, normal);
    if (t == kFar) return kFar;
    const Vec3 d = minus(along(ray.origin, ray.direction, t), center);
    const float away = static_cast<float>(std::sqrt(static_cast<double>(dot(d, d)))), thick = radius * 0.2f;
    return away >= radius - thick && away <= radius + thick ? t : kFar;
}

// How far a mouse path of these pixels goes along an axis, as that looks on screen.
float travel(const Eye& eye, float dx, float dy, const Vec3& axis) {
    const float length = static_cast<float>(std::sqrt(static_cast<double>(dx * dx + dy * dy)));
    if (length < 0.001f) return 0;
    const Vec4 seen = times(eye.view, {axis[0], axis[1], axis[2], 0});
    const Vec4 clip = times(eye.projection, {seen[0], seen[1], seen[2], 0});
    float x = clip[0], y = clip[1];
    const auto to_unit = [&] {
        const float s = inverse_root(x * x + y * y);
        x *= s;
        y *= s;
    };
    if (x * x + y * y > 0.0001f) to_unit();
    if (x * x + y * y < 0.001f) return 0;  // it points at the camera
    to_unit();
    return (dx / length * x + -(dy / length) * y) * length * kBlocksPerPixel;
}

}  // namespace

Mat4 matrix_of(const Transform& t) {
    std::array<double, 3> s, c;
    for (std::size_t i = 0; i < 3; ++i) {
        const double angle = static_cast<double>(t.rotation[i]) * (std::numbers::pi / 180);
        s[i] = std::sin(angle);
        c[i] = std::cos(angle);
    }
    const double m[] = {c[1] * c[2],
                        c[0] * s[2] + s[0] * s[1] * c[2],
                        s[0] * s[2] - c[0] * s[1] * c[2],
                        -c[1] * s[2],
                        c[0] * c[2] - s[0] * s[1] * s[2],
                        s[0] * c[2] + c[0] * s[1] * s[2],
                        s[1],
                        -s[0] * c[1],
                        c[0] * c[1]};
    Mat4 out = identity();
    for (std::size_t column = 0; column < 3; ++column) {
        for (std::size_t row = 0; row < 3; ++row) {
            out[column * 4 + row] = static_cast<float>(m[column * 3 + row] * static_cast<double>(t.scale[column]));
        }
        out[12 + column] = t.position[column];
    }
    return out;
}

Ray ray_at(const Eye& eye, float x, float y) {
    const float right = 2.0f * x / eye.width - 1.0f, up = 1.0f - 2.0f * y / eye.height;
    const Mat4 from_clip = inverse_perspective(eye.projection), from_view = inverse_rigid(eye.view);
    const auto world = [&](float depth) {
        Vec4 v = times(from_clip, {right, up, depth, 1});
        if (std::abs(v[3]) > 0.0001f) {
            const float inverse = 1.0f / v[3];
            for (float& f : v) f *= inverse;
        }
        v = times(from_view, v);
        return Vec3{v[0], v[1], v[2]};
    };
    const Vec3 front = world(-1), back = world(1);
    return {front, unit(unit(minus(back, front)))};  // twice, as there
}

float Gizmo::size_for(const Vec3& low, const Vec3& high) {
    const float extent = std::max({high[0] - low[0], high[1] - low[1], high[2] - low[2]});
    return extent < 0.001f ? 1 : std::clamp(extent * 0.3f, 0.5f, 5.0f);
}

Gizmo::Handle Gizmo::hover(const Eye& eye, float x, float y) {
    if (dragging()) return active_;
    const Ray ray = ray_at(eye, x, y);
    hovered_ = Handle::none;
    float nearest = kFar;
    const auto offer = [&](Handle h, float distance) {
        if (distance < nearest) nearest = distance, hovered_ = h;
    };
    const float arrow = kArrow * size_;
    switch (mode) {
        case Mode::move:
            for (const Handle h : kAxes) offer(h, hit_sphere(ray, along(center_, axis_of(h), arrow * 0.75f), arrow * 0.3f));
            for (const Handle h : kPlanes) {
                const float plane = kPlane * size_, out = kPlaneOffset * size_ + plane * 0.5f;
                const auto [a, b] = axes_of(h);
                offer(h, hit_sphere(ray, along(along(center_, axis_of(a), out), axis_of(b), out), plane * 0.7f));
            }
            break;
        case Mode::turn:
            for (const Handle h : kAxes) offer(h, hit_ring(ray, center_, axis_of(h), kRing * size_));
            break;
        case Mode::scale:
            for (const Handle h : kAxes) offer(h, hit_sphere(ray, along(center_, axis_of(h), arrow), kBox * size_ * 0.866f));
            offer(Handle::all, hit_sphere(ray, center_, kCenterBox * size_ * 0.866f));
            break;
    }
    return hovered_;
}

bool Gizmo::press(float x, float y, const Transform& now) {
    if (hovered_ == Handle::none) return false;
    active_ = hovered_;
    from_x_ = x;
    from_y_ = y;
    start_ = now;
    return true;
}

std::optional<Transform> Gizmo::drag(const Eye& eye, float x, float y) const {
    if (!dragging()) return std::nullopt;
    Transform t = start_;
    const float dx = x - from_x_, dy = y - from_y_;
    if (mode == Mode::move) {
        const auto [first, second] = is_axis(active_) ? std::pair{active_, Handle::none} : axes_of(active_);
        const float one = travel(eye, dx, dy, axis_of(first));
        const float two = second == Handle::none ? 0 : travel(eye, dx, dy, axis_of(second));
        t.position = along(t.position, axis_of(first), one);
        if (second != Handle::none) t.position = along(t.position, axis_of(second), two);
        if (snap.on) {
            for (float& f : t.position) f = snapped(f, snap.move);
        }
    } else if (mode == Mode::turn) {
        const Vec3 axis = axis_of(active_);
        const Ray now = ray_at(eye, x, y), then = ray_at(eye, from_x_, from_y_);
        const float to = hit_plane(now, center_, axis), from = hit_plane(then, center_, axis);
        if (to == kFar || from == kFar) return std::nullopt;
        const Vec3 b = unit(minus(along(now.origin, now.direction, to), center_));
        const Vec3 a = unit(minus(along(then.origin, then.direction, from), center_));
        float angle = static_cast<float>(std::acos(static_cast<double>(std::clamp(dot(a, b), -1.0f, 1.0f))));
        if (dot(cross(a, b), axis) < 0) angle = -angle;
        float degrees = static_cast<float>(static_cast<double>(angle) * (180.0 / std::numbers::pi));
        if (!std::isfinite(degrees)) return std::nullopt;  // the mouse is right on the middle
        if (snap.on) degrees = snapped(degrees, snap.turn);
        for (std::size_t i = 0; i < 3; ++i) t.rotation[i] += axis[i] * degrees;
    } else {
        const bool every = uniform || active_ == Handle::all;
        float factor = every ? 1.0f + dy * 0.05f : 1.0f + travel(eye, dx, dy, axis_of(active_)) * 0.1f;
        if (snap.on) factor = snapped(factor, snap.scale);
        const Vec3 axis = axis_of(active_);
        for (std::size_t i = 0; i < 3; ++i) {
            if (every || axis[i] != 0) t.scale[i] *= factor;
        }
    }
    return t;
}

namespace {

struct Color {
    float r, g, b;
};
constexpr Color kAxisColors[] = {{0.9f, 0.2f, 0.2f}, {0.2f, 0.85f, 0.2f}, {0.3f, 0.4f, 0.95f}};
constexpr Color kPlaneColors[] = {{0.85f, 0.8f, 0.15f}, {0.8f, 0.2f, 0.75f}, {0.15f, 0.8f, 0.8f}};
constexpr Color kCenterColor{0.9f, 0.9f, 0.9f};

}  // namespace

void draw_gizmo(const Gizmo& g, mdd_buffer* into) {
    const auto style = [&](Handle h, const Color& c, float width, float alpha = 1) {
        const bool held = g.active() == h, lit = held || (!g.dragging() && g.hovered() == h);
        const float light = held ? 0.55f : lit ? 0.35f : 0;  // towards white
        const auto toward = [&](float v) { return v + (1 - v) * light; };
        const float shown = g.dragging() && !held ? alpha * 0.35f : lit ? std::min(1.f, alpha * 2) : alpha;
        return mdd_style{{toward(c.r), toward(c.g), toward(c.b), shown}, lit ? width + 1 : width, 0, MDD_THROUGH, 0};
    };
    const auto at = [&](const Vec3& a, float s, const Vec3& b = {}, float t = 0) {
        const Vec3 p = along(along(g.center(), a, s), b, t);
        return std::array<double, 3>{static_cast<double>(p[0]), static_cast<double>(p[1]), static_cast<double>(p[2])};
    };
    std::vector<double> lines;
    const auto line = [&](const std::array<double, 3>& a, const std::array<double, 3>& b) {
        lines.insert(lines.end(), a.begin(), a.end());
        lines.insert(lines.end(), b.begin(), b.end());
    };
    const auto draw = [&](const mdd_style& s) {
        mdd_lines(into, lines.data(), static_cast<std::int32_t>(lines.size() / 6), &s);
        lines.clear();
    };
    const float arrow = kArrow * g.size();
    for (std::size_t i = 0; i < 3; ++i) {
        const Handle h = kAxes[i];
        const Vec3 axis = axis_of(h);
        if (g.mode == Gizmo::Mode::turn) {
            const auto center = at(axis, 0);
            const mdd_style s = style(h, kAxisColors[i], 3);
            mdd_circle(into, center.data(), axis.data(), static_cast<double>(kRing * g.size()), &s);
            continue;
        }
        const mdd_style s = style(h, kAxisColors[i], 3);
        line(at(axis, 0), at(axis, g.mode == Gizmo::Mode::move ? arrow * 0.8f : arrow));
        if (g.mode == Gizmo::Mode::move) {
            // The tip: lines from it to a circle, close enough together to look solid.
            const Vec3 u = axis_of(kAxes[(i + 1) % 3]), v = axis_of(kAxes[(i + 2) % 3]);
            constexpr int around = 24;
            const auto rim = [&](int k) {
                const float a = static_cast<float>(k) * 2 * std::numbers::pi_v<float> / around, r = arrow * 0.05f;
                auto p = at(axis, arrow * 0.8f);
                for (std::size_t c = 0; c < 3; ++c) p[c] += static_cast<double>((u[c] * std::cos(a) + v[c] * std::sin(a)) * r);
                return p;
            };
            for (int k = 0; k < around; ++k) {
                line(rim(k), at(axis, arrow));
                line(rim(k), rim(k + 1));
            }
            draw(s);
        } else {
            draw(s);
            const auto end = at(axis, arrow);
            const mdd_style box = style(h, kAxisColors[i], 11);
            mdd_points(into, end.data(), 1, &box);
        }
    }
    if (g.mode == Gizmo::Mode::move) {
        for (std::size_t i = 0; i < 3; ++i) {
            const auto [a, b] = axes_of(kPlanes[i]);
            const Vec3 u = axis_of(a), v = axis_of(b);
            const float low = kPlaneOffset * g.size(), high = low + kPlane * g.size();
            constexpr int across = 12;
            for (int k = 0; k <= across; ++k) {
                const float t = low + (high - low) * static_cast<float>(k) / across;
                line(at(u, low, v, t), at(u, high, v, t));
            }
            draw(style(kPlanes[i], kPlaneColors[i], 2, 0.4f));
            line(at(u, high, v, low), at(u, high, v, high));
            line(at(u, high, v, high), at(u, low, v, high));
            draw(style(kPlanes[i], kPlaneColors[i], 2));
        }
    } else if (g.mode == Gizmo::Mode::scale) {
        const auto center = at({}, 0);
        const mdd_style s = style(Handle::all, kCenterColor, 13);
        mdd_points(into, center.data(), 1, &s);
    }
}

}  // namespace mason::editor
