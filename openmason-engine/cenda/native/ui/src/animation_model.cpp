#include "animation_model.hpp"

#include "fields.hpp"

#include <algorithm>

namespace mason::ui {

std::optional<Loop> loop_mode(std::string_view wire) {
    if (wire == "once") return Loop::kOnce;
    if (wire == "loop") return Loop::kLoop;
    if (wire == "ping-pong") return Loop::kPingPong;
    return std::nullopt;
}

const StateMachine::State* StateMachine::state(std::string_view name) const {
    const auto it = std::ranges::find(states, name, &State::name);
    return it == states.end() ? nullptr : &*it;
}

const StateMachine::Change* StateMachine::transition(std::string_view from, std::string_view to) const {
    const Change* any = nullptr;
    for (const Change& t : transitions) {
        if (t.to != to) continue;
        if (t.from == from) return &t;
        if (t.from == "*") any = &t;
    }
    return any;
}

std::shared_ptr<const Clip> read_clip(const Value& v) {
    return std::make_shared<const Clip>(Clip{text(v, "id"), number(v, "duration", 0), loop_mode(text(v, "loop")).value_or(Loop::kOnce),
        list_of(v, "tracks", [](const Value& t) {
            return AnimTrack{text(t, "target"), text(t, "property"), list_of(t, "keys", [](const Value& k) {
                const Value* value = k.field("value");
                return AnimKey{number(k, "time", 0), value == nullptr ? Value() : *value, read_easing(k)};
            })};
        }),
        list_of(v, "events", [](const Value& e) { return AnimEvent{number(e, "time", 0), text(e, "name")}; }), v});
}

std::shared_ptr<const StateMachine> read_state_machine(const Value& v) {
    return std::make_shared<const StateMachine>(StateMachine{text(v, "id"), text(v, "driver") == "interaction", text(v, "element"), text(v, "initial"),
        list_of(v, "states", [](const Value& s) { return StateMachine::State{text(s, "name"), text(s, "clip")}; }),
        list_of(v, "transitions", [](const Value& t) {
            const std::string from = text(t, "from");
            return StateMachine::Change{from.empty() ? "*" : from, text(t, "to"), text(t, "clip"), text(t, "reduced"), number(t, "blend", 0)};
        }), v});
}

std::shared_ptr<const Animations> read_animations(const Value& document) {
    auto out = std::make_shared<Animations>();
    const auto parts = [&document](std::string_view key, auto& into, auto read) {
        const Value* all = document.field(key);
        if (const Object* o = all == nullptr ? nullptr : all->object()) for (const Field& f : *o) into[f.first] = read(f.second);
    };
    parts("animations", out->clips, read_clip);
    parts("stateMachines", out->machines, read_state_machine);
    return out;
}

}  // namespace mason::ui
