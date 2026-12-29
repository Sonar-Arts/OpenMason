#include "fx/fresh_entries.hpp"

namespace mason::editor::fx {

namespace {

// Of a system with one emitter and that.
template <typename Fill>
Value entry(const char* section, const Fill& fill) {
    omfx::Effect e;
    e.name = "effect";
    omfx::Document d;
    d.system = omfx::single(e, 1);
    d.effects = {e};
    fill(d.system);
    return parse_json(omfx::system_json(d)).value_or(Value())[section].array()->front();
}

}  // namespace

Value fresh_binding(const omfx::System& s) {
    Value v = entry("bindings", [](omfx::System& one) {
        one.parameters = {{"p", omfx::ParameterType::scalar, {1, 0, 0, 0}}};
        one.bindings = {{"p", omfx::Target::rate, {}, 1, 0}};
    });
    if (!s.parameters.empty()) v.set("parameter", s.parameters.front().name);
    return v;
}

Value fresh_event(const std::string& emitter) {
    Value v = entry("events", [](omfx::System& one) {
        omfx::EventHandler h;
        h.source = one.emitters.front().name;
        h.forward = "event";
        one.handlers = {h};
    });
    v.set("source", emitter);
    return v;
}

Value fresh_cue() {
    return entry("cues", [](omfx::System& one) { one.cues = {{omfx::CueTrigger::play, {}, "sound", 1}}; });
}

Value fresh_light() { return Object{{"color", "#FFC080FF"}, {"intensity", 1.0}, {"radius", 8.0}}; }

}  // namespace mason::editor::fx
