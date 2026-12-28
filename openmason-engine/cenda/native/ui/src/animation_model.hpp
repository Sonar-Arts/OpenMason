// Animation clips and UI state machines as documents carry them (docs/ui-program/ui-animation.md): immutable, shared,
// in their canonical order once read.
#pragma once

#include "document.hpp"

namespace mason::ui {

struct AnimKey {
    double time = 0;
    Value value;
    Easing easing = {};  // shapes the segment to the next key
    ValueMap unknown = {};
};

struct AnimTrack {
    std::string target;    // a node id of the clip's document
    std::string property;  // "style:opacity", "prop:value"
    std::vector<AnimKey> keys;  // strictly increasing times
    ValueMap unknown = {};
};

struct AnimEvent {
    double time = 0;
    std::string name;
    ValueMap unknown = {};
};

enum class Loop { kOnce, kLoop, kPingPong };
template <>
struct Words<Loop> { static constexpr std::string_view names[] = {"once", "loop", "ping-pong"}; };

struct Clip {
    std::string id;
    double duration = 0;
    Loop loop = Loop::kOnce;
    std::vector<AnimTrack> tracks;
    std::vector<AnimEvent> events;
    ValueMap unknown = {};
    Value source = {};  // what the runtime read it from: a clip changed when this did
};

struct StateMachine {
    struct State {
        std::string name;
        std::optional<std::string> clip;  // none: the cascade
        ValueMap unknown = {};
    };
    struct Change {
        std::string from, to;  // from "*": any state
        std::optional<std::string> clip, reduced;  // played on the way in; `reduced` instead of it under reduced motion
        double blend = 0;
        ValueMap unknown = {};
    };

    std::string id;
    bool interaction = false;  // follows the pseudo-states of `element`; else scripts set the state
    std::optional<std::string> element;
    std::string initial;
    std::vector<State> states;
    std::vector<Change> transitions;
    ValueMap unknown = {};
    Value source = {};

    const State* state(std::string_view name) const;
    const Change* transition(std::string_view from, std::string_view to) const;  // an exact `from` beats "*"
};

// The animated parts of one document, by id.
struct Animations {
    std::map<std::string, std::shared_ptr<const Clip>, std::less<>> clips;
    std::map<std::string, std::shared_ptr<const StateMachine>, std::less<>> machines;
};

Clip read_clip(RecordReader& r, const std::string* id = nullptr);
StateMachine read_state_machine(RecordReader& r, const std::string* id = nullptr);
Value write_clip(const Clip& c, Form form = Form::kCanonical);
Value write_state_machine(const StateMachine& m, Form form = Form::kCanonical);

std::shared_ptr<const Clip> read_clip(const Value& value);
std::shared_ptr<const StateMachine> read_state_machine(const Value& value);
// The fields "animations" and "stateMachines" ({id: part}) of what read_document reads.
std::shared_ptr<const Animations> read_animations(const Value& document);

}  // namespace mason::ui
