#include "animation_model.hpp"

#include <algorithm>
#include <tuple>

namespace mason::ui {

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

Clip read_clip(RecordReader& r, const std::string* id) {
    Clip c;
    c.id = read_part_id(r, "Clip", id);
    c.duration = r.required_number("duration", 0, kMaxSeconds);
    c.loop = r.optional_enum("loop", Loop::kOnce);
    c.tracks = r.list("tracks", [](RecordReader& t) {
        std::vector<AnimKey> keys = t.list("keys", [](RecordReader& k) {
            const Value* value = k.raw("value");
            if (value == nullptr) k.missing("value");
            AnimKey key{k.required_number("time", 0, kMaxSeconds), value == nullptr ? Value() : canonical(*value)};
            key.easing = read_easing(k);
            key.unknown = k.unknown();
            return key;
        });
        return AnimTrack{t.required_text("target"), t.required_text("property"), std::move(keys), t.unknown()};
    });
    c.events = r.list("events", [](RecordReader& e) { return AnimEvent{e.required_number("time", 0, kMaxSeconds), e.required_text("name"), e.unknown()}; });
    std::ranges::stable_sort(c.tracks, {}, [](const AnimTrack& t) { return std::tie(t.target, t.property); });
    std::ranges::stable_sort(c.events, [](const AnimEvent& a, const AnimEvent& b) { return std::tie(a.time, a.name) < std::tie(b.time, b.name); });
    c.unknown = r.unknown();
    return c;
}

Value write_clip(const Clip& c, Form form) {
    return RecordWriter(form).put("id", c.id).put("duration", c.duration).word_unless("loop", c.loop, Loop::kOnce)
        .list("tracks", c.tracks, [form](const AnimTrack& t) {
            return RecordWriter(form).put("target", t.target).put("property", t.property).list("keys", t.keys, [form](const AnimKey& k) {
                RecordWriter w(form);
                w.put("time", k.time).put("value", k.value).word_unless("easing", k.easing.curve, Easing::Curve::kLinear);
                write_bezier(w, k.easing);
                return w.unknown(k.unknown).build();
            }).unknown(t.unknown).build();
        })
        .list("events", c.events, [form](const AnimEvent& e) { return RecordWriter(form).put("time", e.time).put("name", e.name).unknown(e.unknown).build(); })
        .unknown(c.unknown).build();
}

namespace {

enum class Driver { kManual, kInteraction };

}  // namespace

template <>
struct Words<Driver> { static constexpr std::string_view names[] = {"manual", "interaction"}; };

StateMachine read_state_machine(RecordReader& r, const std::string* id) {
    StateMachine m;
    m.id = read_part_id(r, "State machine", id);
    m.interaction = r.optional_enum("driver", Driver::kManual) == Driver::kInteraction;
    m.element = r.optional_text("element");
    m.initial = r.required_text("initial");
    m.states = r.list("states", [](RecordReader& s) { return StateMachine::State{s.required_text("name"), s.optional_text("clip"), s.unknown()}; });
    m.transitions = r.list("transitions", [](RecordReader& t) {
        StateMachine::Change c{t.optional_text("from").value_or("*"), t.required_text("to"), t.optional_text("clip"), {}};
        c.blend = t.optional_number("blend", 0, 0, kMaxSeconds);
        c.reduced = t.optional_text("reduced");
        c.unknown = t.unknown();
        return c;
    });
    std::ranges::stable_sort(m.states, {}, &StateMachine::State::name);
    std::ranges::stable_sort(m.transitions, {}, [](const StateMachine::Change& t) { return std::tie(t.from, t.to); });
    m.unknown = r.unknown();
    return m;
}

Value write_state_machine(const StateMachine& m, Form form) {
    return RecordWriter(form).put("id", m.id).word_unless("driver", m.interaction ? Driver::kInteraction : Driver::kManual, Driver::kManual)
        .text("element", m.element).put("initial", m.initial)
        .list("states", m.states, [form](const StateMachine::State& s) { return RecordWriter(form).put("name", s.name).text("clip", s.clip).unknown(s.unknown).build(); })
        .list("transitions", m.transitions, [form](const StateMachine::Change& t) {
            return RecordWriter(form).put_unless("from", t.from, std::string("*")).put("to", t.to).text("clip", t.clip).put_unless("blend", t.blend, 0.0)
                .text("reduced", t.reduced).unknown(t.unknown).build();
        })
        .unknown(m.unknown).build();
}

std::shared_ptr<const Clip> read_clip(const Value& v) {
    RecordReader r(&v, {}, nullptr);
    Clip c = read_clip(r);
    c.source = v;
    return std::make_shared<const Clip>(std::move(c));
}

std::shared_ptr<const StateMachine> read_state_machine(const Value& v) {
    RecordReader r(&v, {}, nullptr);
    StateMachine m = read_state_machine(r);
    m.source = v;
    return std::make_shared<const StateMachine>(std::move(m));
}

std::shared_ptr<const Animations> read_animations(const Value& document) {
    auto out = std::make_shared<Animations>();
    const auto parts = [&document](std::string_view key, auto& into, auto read) {
        const Value* all = document.field(key);
        if (const Object* o = all == nullptr ? nullptr : all->object()) for (const Field& f : *o) into[f.first] = read(f.second);
    };
    parts("animations", out->clips, [](const Value& c) { return read_clip(c); });
    parts("stateMachines", out->machines, [](const Value& m) { return read_state_machine(m); });
    return out;
}

}  // namespace mason::ui
