// Points in a 3D view that the mouse can take hold of and move, in the plane that faces the camera: the targets of a control rig.
#pragma once

#include "view/gizmo.hpp"

#include <span>
#include <string>

namespace mason::editor {

struct DragPoint {
    std::string id;
    Vec3 at{};
};

// Where a point is in the picture, in the units of the mouse. Nothing when it is behind the camera.
std::optional<std::array<float, 2>> on_picture(const Eye& eye, const Vec3& point);

class PointDrag {
public:
    static constexpr float kReach = 10;  // units of the mouse

    // Takes hold of the point nearest to the mouse. False when none is near.
    bool press(const Eye& eye, float x, float y, std::span<const DragPoint> points);
    // Where it is with the mouse here. Nothing when that cannot be said.
    std::optional<Vec3> drag(const Eye& eye, float x, float y);
    void release() { held_.reset(); }
    // Null when nothing is held.
    const DragPoint* held() const { return held_ ? &*held_ : nullptr; }

private:
    std::optional<DragPoint> held_;
};

}  // namespace mason::editor
