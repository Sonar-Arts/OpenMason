// What a timeline shows of an animation: rows of keys, those that are chosen in one of them, and the operations that move or
// remove them. Without a window.
#pragma once

#include "model/animation_document.hpp"

#include <set>

namespace mason::editor {

struct KeyRow {
    enum class Kind { notifies, markers, effector, weight, joint, shape };
    Kind kind = Kind::notifies;
    std::string target;  // the effector, the track's target, the shape key; "" for the others
    std::string label;
    int joint = -1;      // of the model
    std::vector<float> times;
    bool can_move() const { return kind != Kind::notifies && kind != Kind::markers; }
};

// Notifies, markers, the control rig, then of this layer: its weight (the base has none), its joints, its shape keys.
std::vector<KeyRow> key_rows(const AnimationState& animation, int layer);

struct KeyChoice {
    std::optional<KeyRow::Kind> row;  // nothing: no row is chosen
    std::string target;
    std::set<float> times;

    bool is(const KeyRow& r) const { return row == r.kind && target == r.target; }
    void choose(const KeyRow& r) { row = r.kind, target = r.target, times.clear(); }
    void clear() { *this = {}; }
};

// The operations; empty when there is nothing to do. They are of keys that are there: chosen times without one are left out
// where the engine would refuse them.
Array remove_keys(const AnimationState& animation, int layer, const KeyChoice& keys);
Array move_keys(const AnimationState& animation, int layer, const KeyChoice& keys, float offset);
Array ease_keys(const AnimationState& animation, int layer, const KeyChoice& keys, const std::string& easing);  // of joints only
Array remove_track(const AnimationState& animation, int layer, const KeyChoice& keys);                          // of a joint or a shape key

// A curve's value at a time, in straight lines from key to key.
float value_at(const std::vector<AnimationState::Key>& keys, float time);

inline constexpr const char* kEasings[] = {"LINEAR", "EASE_IN", "EASE_OUT", "EASE_IN_OUT", "STEP"};

}  // namespace mason::editor
