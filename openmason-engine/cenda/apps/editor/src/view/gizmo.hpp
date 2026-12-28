// The transform gizmo: arrows, rings or boxes at an object, which the mouse drags to move, turn or scale it. Any 3D view can
// have one; what it changes is a Transform the workspace gives it and takes back.
//
// Handles, reach and drags are those of the Java editor's gizmo, float by float (JOML's formulas): the same mouse path gives
// the same transform. tests/fixtures/editor/gizmo_drags.txt was recorded from it.
//
// A frame: place it, hover (nothing while it drags), press / drag / release as the mouse does, then draw_gizmo.
#pragma once

#include "view/camera.hpp"

#include "mason/debug_draw.h"

#include <optional>

namespace mason::editor {

struct Transform {
    Vec3 position{}, rotation{}, scale{1, 1, 1};  // degrees, about X, then Y, then Z
    friend bool operator==(const Transform&, const Transform&) = default;
};
Mat4 matrix_of(const Transform& t);

// What the mouse looks through: the camera, and the size of the picture in the units of the mouse.
struct Eye {
    Mat4 view = identity(), projection = identity();
    float width = 1, height = 1;
};
struct Ray {
    Vec3 origin{}, direction{};  // of length 1
};
Ray ray_at(const Eye& eye, float x, float y);  // y downwards

class Gizmo {
public:
    enum class Mode { move, turn, scale };
    enum class Handle { none, x, y, z, xy, xz, yz, all };
    struct Snap {
        bool on = false;
        float move = 0.5f;           // blocks: positions land on multiples of it
        float turn = 0, scale = 0;   // degrees and shares a drag goes in; 0 = freely
    };

    Mode mode = Mode::move;
    Snap snap;
    bool uniform = true;  // a box on an axis scales all three

    // Where it stands and how large it is; also while it drags, when the object moves.
    void place(const Vec3& center, float size) { center_ = center, size_ = size; }
    // The size for an object of these bounds.
    static float size_for(const Vec3& low, const Vec3& high);

    Handle hover(const Eye& eye, float x, float y);
    void leave() { hovered_ = Handle::none; }  // the mouse is elsewhere
    // Takes hold of the handle under the mouse. False when there is none.
    bool press(float x, float y, const Transform& now);
    // Where the object is with the mouse here. Nothing when that cannot be said (a ring seen from its edge).
    std::optional<Transform> drag(const Eye& eye, float x, float y) const;
    void release() { active_ = Handle::none; }

    bool dragging() const { return active_ != Handle::none; }
    Handle hovered() const { return hovered_; }
    Handle active() const { return active_; }
    const Transform& start() const { return start_; }  // of the drag
    const Vec3& center() const { return center_; }
    float size() const { return size_; }

private:
    Vec3 center_{};
    float size_ = 1;
    Handle hovered_ = Handle::none, active_ = Handle::none;
    float from_x_ = 0, from_y_ = 0;
    Transform start_;
};

// Adds it to what a view shows, over everything.
void draw_gizmo(const Gizmo& gizmo, mdd_buffer* into);

}  // namespace mason::editor
