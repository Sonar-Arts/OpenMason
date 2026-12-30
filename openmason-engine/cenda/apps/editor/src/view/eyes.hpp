// A character seen by itself: from its eyes, its arms alone, through a lens of their own, as a game draws them (cenda/rig.h,
// "First-person view").
#pragma once

#include "model/character_document.hpp"
#include "view/camera.hpp"

#include <functional>

namespace mason::editor {

class EyesView {
public:
    static constexpr float kMinFov = 20, kMaxFov = 120;

    float yaw = 0, pitch = 0, fov = 70;  // degrees: to the left, upwards, from top to bottom
    bool arms_follow = true;             // they turn with the look
    void turn(float dx, float dy);       // by a drag, in pixels
    void zoom(float wheel);

    // Poses the character again, moved by a matrix. False when there is nothing to pose.
    using Pose = std::function<bool(const float* base, std::vector<float>& skin, std::vector<float>& world)>;
    // For a pose the character is in. False when it cannot see: problem() says why.
    bool look(const CharacterDocument& character, const float* skin, const float* world, const Pose& pose, float aspect);

    const Lens& lens() const { return lens_; }           // for Viewport::render
    const float* skin() const { return skin_.data(); }  // the arms; for Scene
    const std::string& problem() const { return problem_; }

private:
    Lens lens_{};
    std::vector<float> skin_, world_;
    std::string problem_;
};

}  // namespace mason::editor
