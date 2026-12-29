// Things placed in a space, by the boxes around them: what the mouse is on, where something dropped lands, and how a group follows the one
// that is dragged. All of it as in the Java editor; tests/fixtures/editor/scenes/geometry.txt was recorded from it.
#pragma once

#include "view/gizmo.hpp"

#include "omformat/omsc.hpp"

#include <span>

namespace mason::editor {

struct Box {
    Vec3 low{}, high{};
    Vec3 middle() const { return {(low[0] + high[0]) * 0.5f, (low[1] + high[1]) * 0.5f, (low[2] + high[2]) * 0.5f}; }
    float extent() const;  // along its longest side
};

struct PlacedBox {
    Box box;  // around the thing, in its own space
    Transform placed;
};

Box box_of(const PlacedBox& p);  // in the world, along its axes
Box around(std::span<const PlacedBox> all);  // nothing at the origin when there are none

struct BoxHit {
    int which = -1;
    float distance = 0;
};
// The nearest one on the ray. A turned one is not hit beside itself: its own box counts, not the one in the world.
BoxHit hit_box(const Ray& ray, std::span<const PlacedBox> all);

// On the ground (y = 0) under the mouse, or some way in front of the camera when that looks elsewhere.
Vec3 drop_point(const Eye& eye, float x, float y);
Vec3 snapped_on_ground(Vec3 p, float step);  // height stays

// Where another one of a group is, when the one that is dragged went from `from` to `to`: moved and turned by as much, scaled by the same share.
Transform following(const Transform& start, const Transform& from, const Transform& to);

// The camera as a scene's file has it, and back.
cenda::omformat::omsc::Camera camera_state(const Camera& c);
void set_camera(Camera& c, const cenda::omformat::omsc::Camera& state);

}  // namespace mason::editor
