// Where a camera has to be to see something: how the tools for it reckon, as in the Java editor.
//
// The camera goes round its target: eye = target + distance * (cos(pitch) sin(yaw), sin(pitch), cos(pitch) cos(yaw)), degrees, Y up. Models look to
// -Z, so their front is seen from yaw 180.
#pragma once

#include "view/camera.hpp"

#include <string_view>
#include <vector>

namespace mason::editor::agent {

struct Orbit {
    float distance = 0, yaw = 0, pitch = 0;
};
// From this eye to this target. Throws Refusal when they are one point.
Orbit orbit_from(const Vec3& eye, const Vec3& target);
// "front": the side of the model that is seen. distance stays 0. Throws Refusal.
Orbit orbit_named(std::string_view view);

inline constexpr float kSmallestRadius = 0.01f;  // that is framed
// How far away a ball of this radius fills the narrower side of the picture; margin over 1 leaves room around it.
float distance_to_fit(float radius, float fov, float aspect, float margin);

struct Around {
    Vec3 low{}, high{};
    bool any = false;

    void add(const Vec3& p);
    Vec3 middle() const;
    float radius() const;  // of the ball around the box
};

}  // namespace mason::editor::agent
