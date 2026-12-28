// An animation at a time: the pose of its model, its shape keys, and the handles of its control rig. What it shows is what the
// engine bakes, so what a game plays. Looking at it changes nothing in the document.
#pragma once

#include "model/animation_document.hpp"

#include <span>

namespace mason::editor {

struct AnimationHandle {
    using Vector = AnimationState::Vector;
    std::string effector, kind;
    Vector target{}, end{};      // end: where the joints alone would put the limb's end
    std::optional<Vector> pole;  // where its middle bends to
    float weight = 0;
};

class AnimationPlayer {
public:
    using Matrix = std::array<float, 16>;  // column by column

    explicit AnimationPlayer(const AnimationDocument& document) : document_(document) {}

    bool playing = false;
    bool joints_only = false;  // the layers without the control rig
    bool in_place = false;     // without the root motion's way

    float time() const { return time_; }
    void seek(float seconds);     // stops at the ends
    void seek_frame(float seconds);  // to the frame nearest to it
    void step(int frames);        // and stands still there
    void advance(float seconds);  // when it plays; begins again at the end
    float snapped(float seconds) const;

    // Poses the model where it is now. The others are of the last time. Throws std::runtime_error.
    void pose();
    const float* skin() const { return skin_.empty() ? nullptr : skin_.data(); }  // a matrix a joint
    const float* world() const { return world_.empty() ? nullptr : world_.data(); }
    const Matrix& base() const { return base_; }  // the way that was taken away, for in_place
    const cc_overlay* overlay() const { return overlay_.get(); }  // where the joints are, without `base`
    // The same pose, moved by a matrix (view/eyes.hpp).
    bool pose_again(const float* moved, std::vector<float>& skin, std::vector<float>& world) const;

    // Those of the model, in its order; `keyed`: the clip has a track of it.
    struct Shape {
        std::string name;
        float low = 0, high = 1;
        bool keyed = false;
    };
    const std::vector<Shape>& shapes() const { return shapes_; }
    std::span<const float> weights() const { return weights_; }

    const std::vector<AnimationHandle>& handles() const { return handles_; }  // without `base`
    const AnimationHandle* handle(std::string_view effector) const;

private:
    int stage() const { return joints_only ? CM_STAGE_LAYERS : CM_STAGE_FINAL; }
    void take_shapes();

    const AnimationDocument& document_;
    float time_ = 0;
    std::vector<float> locals_, skin_, world_, weights_;
    std::vector<Shape> shapes_;
    std::vector<AnimationHandle> handles_;
    Matrix base_{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    Handle<cc_overlay, cc_overlay_destroy> overlay_;
    struct Posed {
        std::int64_t revision = -1;
        float time = -1;
        int stage = -1;
        bool in_place = false;
        friend bool operator==(const Posed&, const Posed&) = default;
    } posed_;
};

// A clip of another character, to look at and to bake onto the one an animation is of. Both need roles.
class RetargetSource {
public:
    // Throws std::runtime_error.
    RetargetSource(const fs::path& character, const fs::path& clip, const fs::path& project, const Contributions& known);

    const fs::path& clip_file() const { return clip_file_; }
    const CharacterDocument& character() const { return character_; }
    // Where it is at this time; it begins again at its end. A matrix a joint.
    const float* pose(float seconds);
    // Into a layer, which is made, or whose keys are replaced: one step to undo.
    void bake_onto(AnimationDocument& animation, const std::string& layer) const;

private:
    fs::path clip_file_;
    CharacterDocument character_;
    Handle<cm_clip, cm_clip_destroy> clip_;
    Handle<cm_author, cm_author_destroy> player_;
    float duration_ = 0;
    std::vector<float> skin_;
};

}  // namespace mason::editor
