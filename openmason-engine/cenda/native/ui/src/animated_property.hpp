// How the values of an animated property combine (docs/ui-program/ui-animation.md): the rules of the sampler, which an editor's timeline
// asks, too. Numbers and lengths of one unit are blended, colours byte by byte; everything else switches at the end of its segment.
#pragma once

#include "animation_model.hpp"
#include "style.hpp"

namespace mason::ui {

enum class Interp { kNumber, kInteger, kLength, kOpacity, kColor, kVisibility, kDiscrete };

// What a channel animates. A missing value is a property nothing sets.
struct AnimatedProperty {
    std::string name;
    bool style = true;  // or a property of the widget
    Interp interp = Interp::kDiscrete;

    static std::optional<AnimatedProperty> of_style(std::string_view name);  // none when unknown or custom
    static AnimatedProperty of_prop(std::string name, ValueType type);

    bool motion() const;                         // reduced motion takes it away
    bool eased_by(const Transition* t) const;    // the cascade's own change: "all" leaves out what would relayout every frame
    Value neutral(const Value* other) const;     // what an unset end animates from or to
    // f: how far, eased. A curve may go below 0 and above 1; opacity, colours and sizes stay inside what they can be.
    Value mix(const std::optional<Value>& start, const std::optional<Value>& end, float f) const;
    // A key track at clip time `t`: held before the first key and after the last, each segment eased by its first key.
    Value sample(const std::vector<AnimKey>& keys, double t) const;

    // Deltas on top of what shows.
    bool adds_up() const { return interp != Interp::kVisibility && interp != Interp::kDiscrete; }
    Value zero(const Value& other) const;  // that adds nothing, in the unit of `other`
    bool is_zero(const Value& delta) const;
    Value add(const std::optional<Value>& under, const Value& delta) const;
    std::string delta_problem(const Value& v) const;  // why `v` cannot be one; empty when it can
};

}  // namespace mason::ui
