// What a view shows of an animation over its model: the joints in the pose, and the targets of the control rig.
#pragma once

#include "model/animation_player.hpp"

#include "mason/debug_draw.h"

namespace mason::editor {

struct AnimationShapes {
    bool joints = true;
    bool through = true;   // the model does not hide them
    int joint = -1;        // chosen
    std::string effector;  // chosen
};

// Adds them to what a view shows next.
void draw_animation(const AnimationPlayer& player, const CharacterDocument& model, const AnimationShapes& shapes, mdd_buffer* into);

// A point of the model as it is shown, and back (AnimationPlayer::base).
std::array<float, 3> shown_at(const AnimationPlayer& player, const std::array<float, 3>& point);
std::array<float, 3> model_point(const AnimationPlayer& player, const std::array<float, 3>& shown);

}  // namespace mason::editor
