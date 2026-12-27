// Animation clips and UI state machines as documents carry them (docs/ui-program/ui-animation.md): immutable, shared,
// read from what AnimationCodec and StateMachineCodec write.
#pragma once

#include "document.hpp"

namespace mason::ui {

struct AnimKey {
    double time = 0;
    Value value;
    Easing easing;  // shapes the segment to the next key
};

struct AnimTrack {
    std::string target;    // a node id of the clip's document
    std::string property;  // "style:opacity", "prop:value"
    std::vector<AnimKey> keys;  // strictly increasing times
};

struct AnimEvent {
    double time = 0;
    std::string name;
};

enum class Loop { kOnce, kLoop, kPingPong };
std::optional<Loop> loop_mode(std::string_view wire);

struct Clip {
    std::string id;
    double duration = 0;
    Loop loop = Loop::kOnce;
    std::vector<AnimTrack> tracks;
    std::vector<AnimEvent> events;
    Value source;  // what it was read from: a clip changed when this did
};

struct StateMachine {
    struct State {
        std::string name, clip;  // no clip: the cascade
    };
    struct Change {
        std::string from, to;  // from "*": any state
        std::string clip, reduced;  // played on the way in; `reduced` instead of it under reduced motion
        double blend = 0;
    };

    std::string id;
    bool interaction = false;  // follows the pseudo-states of `element`; else scripts set the state
    std::string element, initial;
    std::vector<State> states;
    std::vector<Change> transitions;
    Value source;

    const State* state(std::string_view name) const;
    const Change* transition(std::string_view from, std::string_view to) const;  // an exact `from` beats "*"
};

// The animated parts of one document, by id.
struct Animations {
    std::map<std::string, std::shared_ptr<const Clip>, std::less<>> clips;
    std::map<std::string, std::shared_ptr<const StateMachine>, std::less<>> machines;
};

std::shared_ptr<const Clip> read_clip(const Value& value);
std::shared_ptr<const StateMachine> read_state_machine(const Value& value);
// The fields "animations" and "stateMachines" ({id: part}) of what read_document reads.
std::shared_ptr<const Animations> read_animations(const Value& document);

}  // namespace mason::ui
