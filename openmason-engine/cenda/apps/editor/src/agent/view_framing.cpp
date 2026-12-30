#include "agent/view_framing.hpp"

#include "agent/args.hpp"
#include "core/files.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace mason::editor::agent {

namespace {

constexpr double kDegrees = 180.0 / std::numbers::pi;

float length(const Vec3& v) { return static_cast<float>(std::sqrt(static_cast<double>(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]))); }
float degrees(double radians) { return static_cast<float>(radians * kDegrees); }

}  // namespace

Orbit orbit_from(const Vec3& eye, const Vec3& target) {
    const Vec3 off{eye[0] - target[0], eye[1] - target[1], eye[2] - target[2]};
    const float far = length(off);
    if (!(far > 1e-6f)) throw Refusal("eye and target are the same point; give an eye away from the target");
    const float yaw = degrees(std::atan2(static_cast<double>(off[0]), static_cast<double>(off[2])));
    return {far, yaw < 0 ? yaw + 360 : yaw, degrees(std::asin(static_cast<double>(std::clamp(off[1] / far, -1.f, 1.f))))};
}

Orbit orbit_named(std::string_view view) {
    struct Named {
        const char* name;
        float yaw, pitch;
    };
    static constexpr std::array<Named, 7> kNamed{{{"front", 180, 0}, {"back", 0, 0}, {"left", 270, 0}, {"right", 90, 0}, {"top", 180, Camera::kMaxPitch},
                                                  {"bottom", 180, -Camera::kMaxPitch}, {"three_quarter", 135, 25}}};
    std::string wanted = lower(view.substr(view.find_first_not_of(" \t\r\n")));
    wanted.erase(wanted.find_last_not_of(" \t\r\n") + 1);
    std::ranges::replace(wanted, '-', '_');
    if (wanted == "threequarter" || wanted == "3/4") wanted = "three_quarter";
    for (const Named& n : kNamed) {
        if (wanted == n.name) return {0, n.yaw, n.pitch};
    }
    std::vector<std::string> names;
    for (const Named& n : kNamed) names.emplace_back(n.name);
    throw invalid_choice("view", view, names);
}

float distance_to_fit(float radius, float fov, float aspect, float margin) {
    const double upright = static_cast<double>(fov) / kDegrees * 0.5;
    const double across = std::atan(std::tan(upright) * (aspect > 0 && std::isfinite(aspect) ? static_cast<double>(aspect) : 1.0));
    return static_cast<float>(static_cast<double>(std::max(radius, kSmallestRadius) * margin) / std::sin(std::min(upright, across)));
}

void Around::add(const Vec3& p) {
    for (std::size_t c = 0; c < 3; ++c) {
        low[c] = any ? std::min(low[c], p[c]) : p[c];
        high[c] = any ? std::max(high[c], p[c]) : p[c];
    }
    any = true;
}

Vec3 Around::middle() const { return {(low[0] + high[0]) * 0.5f, (low[1] + high[1]) * 0.5f, (low[2] + high[2]) * 0.5f}; }
float Around::radius() const { return length({high[0] - low[0], high[1] - low[1], high[2] - low[2]}) * 0.5f; }

}  // namespace mason::editor::agent
