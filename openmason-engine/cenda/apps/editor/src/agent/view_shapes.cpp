#include "agent/view_shapes.hpp"

#include "agent/args.hpp"
#include "view/camera.hpp"

#include <cmath>
#include <limits>
#include <numbers>

namespace mason::editor::agent {

namespace {

using Point = std::array<double, 3>;

Point point_of(const Vec3& v) { return {static_cast<double>(v[0]), static_cast<double>(v[1]), static_cast<double>(v[2])}; }
float length(const Vec3& v) { return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); }
void check(int status) {
    if (status < 0) throw Refusal(mdd_last_error());
}

float positive(const Value& s, std::string_view key, std::optional<float> fallback = {}) {
    const auto given = number_of(s, key);
    if (!given && !fallback) throw Refusal("missing " + std::string(key));
    const float v = given ? static_cast<float>(*given) : *fallback;
    if (!(v > 0) || std::isinf(v)) throw Refusal(std::string(key) + " must be above 0");
    return v;
}

mdd_style style_of(const Value& s, float width) {
    const std::array<int, 4> c = s["color"].is_null() ? std::array{255, 153, 0, 255} : need_rgba(s, "color");
    const auto seconds = number_of(s, "seconds");
    if (seconds && !(*seconds >= 0)) throw Refusal("seconds must not be negative");
    mdd_style out{};
    for (std::size_t i = 0; i < 4; ++i) out.color[i] = static_cast<float>(c[i]) / 255.0f;
    out.width = positive(s, "width", width);
    out.seconds = seconds ? static_cast<float>(*seconds) : std::numeric_limits<float>::infinity();
    if (flag_or(s, "through", false)) out.flags = MDD_THROUGH;
    return out;
}

std::vector<double> points_of(const Value& s, std::size_t least) {
    const auto p = floats_of(s, "points");
    if (!p || p->size() % 3 != 0 || p->size() < least * 3) throw Refusal("points needs [x,y,z] of at least " + std::to_string(least));
    return {p->begin(), p->end()};
}

Mark camera(const Value& s, const mdd_style& style) {
    const Vec3 eye = need_vec3(s, "eye"), target = need_vec3(s, "target");
    const Vec3 look{target[0] - eye[0], target[1] - eye[1], target[2] - eye[2]};
    const float far_away = length(look);
    if (!(far_away > 0)) throw Refusal("eye and target must differ");
    const float fov = positive(s, "fov", 70.f), near = positive(s, "near", 0.1f), far = positive(s, "far", 10.f);
    if (fov >= 180 || far <= near) throw Refusal("needs fov < 180 and near < far");
    const Vec3 up = std::abs(look[1] / far_away) > 0.999f ? Vec3{0, 0, 1} : Vec3{0, 1, 0};
    const Mat4 seen = product(perspective(fov * std::numbers::pi_v<float> / 180, positive(s, "aspect", 16.f / 9.f), near, far), look_at({}, look, up));
    return [seen, from = point_of(eye), style](mdd_buffer* into) { check(mdd_frustum(into, seen.data(), from.data(), &style)); };
}

Mark mark_from(const Value& s) {
    const std::string type = need_text(s, "type");
    const mdd_style style = style_of(s, type == "points" ? 8 : 2);
    if (type == "path") {
        return [p = points_of(s, 2), closed = flag_or(s, "closed", false), style](mdd_buffer* into) {
            check(mdd_path(into, p.data(), static_cast<std::int32_t>(p.size() / 3), closed, &style));
        };
    }
    if (type == "points") {
        return [p = points_of(s, 1), style](mdd_buffer* into) { check(mdd_points(into, p.data(), static_cast<std::int32_t>(p.size() / 3), &style)); };
    }
    if (type == "box") {
        const Point low = point_of(need_vec3(s, "min")), high = point_of(need_vec3(s, "max"));
        return [low, high, style](mdd_buffer* into) { check(mdd_box(into, low.data(), high.data(), &style)); };
    }
    if (type == "sphere") {
        const Point center = point_of(need_vec3(s, "center"));
        return [center, radius = static_cast<double>(positive(s, "radius")), style](mdd_buffer* into) { check(mdd_sphere(into, center.data(), radius, &style)); };
    }
    if (type == "circle") {
        const Point center = point_of(need_vec3(s, "center"));
        const Vec3 normal = vec3_of(s, "normal").value_or(Vec3{0, 1, 0});
        if (!(length(normal) > 0)) throw Refusal("normal must not be zero");
        return [center, normal, radius = static_cast<double>(positive(s, "radius")), style](mdd_buffer* into) {
            check(mdd_circle(into, center.data(), normal.data(), radius, &style));
        };
    }
    if (type == "camera") return camera(s, style);
    throw Refusal("unknown type " + type);
}

}  // namespace

std::vector<Mark> marks_from(const Value& shapes) {
    std::vector<Mark> out;
    if (shapes.is_null()) return out;
    const Array* const all = shapes.array();
    if (!all) throw Refusal("shapes must be an array");
    for (std::size_t i = 0; i < all->size(); ++i) {
        try {
            out.push_back(mark_from((*all)[i]));
        } catch (const Refusal& why) {
            throw Refusal("shapes[" + std::to_string(i) + "]: " + why.what());
        }
    }
    return out;
}

}  // namespace mason::editor::agent
