// What makes an FX document's parts valid (omformat/omfx.hpp). Every message names the part.

#include "omfx_internal.hpp"

#include <algorithm>
#include <cmath>
#include <set>
#include <stdexcept>

namespace cenda::omformat::omfx {

using namespace detail;

namespace {

template <class... Parts>
void require(bool ok, const Parts&... message) {
    if (!ok) refuse(message...);
}

bool finite(std::initializer_list<float> values) {
    return std::all_of(values.begin(), values.end(), [](float v) { return std::isfinite(v); });
}

bool finite(const std::array<float, 3>& v) { return finite({v[0], v[1], v[2]}); }

void unit(const std::string& name, const char* field, float value) {
    require(value >= 0.F && value <= 1.F, name, ": ", field, " must be in [0, 1], was ", value);
}

template <class Keys>
void ascending(const std::string& name, const char* field, const Keys& keys) {
    require(keys.size() <= kMaxKeys, name, ": at most ", kMaxKeys, " ", field);
    for (std::size_t i = 1; i < keys.size(); i++) {
        require(keys[i].t >= keys[i - 1].t, name, ": ", field, " must be in ascending t order");
    }
}

template <class List>
void each(const List& list) {
    for (const auto& v : list) validate(v);
}

}  // namespace

// ---- the graph -----------------------------------------------------------------------------------

int width(ValueType type) { return type == ValueType::vec3 ? 3 : 1; }

int arity(Op op) {
    switch (op) {
        case Op::constant: case Op::read: case Op::dt: case Op::wind: case Op::random: case Op::trail: return 0;
        case Op::add: case Op::sub: case Op::mul: case Op::div: case Op::min: case Op::max: case Op::dot: case Op::cross:
            return 2;
        case Op::lerp: case Op::clamp: case Op::vec3: return 3;
        default: return 1;
    }
}

std::vector<Module> default_stack(Stage stage) {
    const auto builtins = [](std::initializer_list<const char*> names) {
        std::vector<Module> out;
        for (const char* name : names) out.push_back(Module{name, name, {}});
        return out;
    };
    switch (stage) {
        case Stage::particle_spawn: return builtins({"initialize"});
        case Stage::particle_update: return builtins({"lifetime", "forces", "move", "spin", "trail"});
        case Stage::emitter_update: return builtins({"rate"});
        default: return {};
    }
}

void validate(const Attribute& v) {
    require(!blank(v.name) && v.name.find('.') == std::string::npos, "attribute name must be non-blank and dot-free: '",
            v.name, "'");
    require(v.initial.size() == static_cast<std::size_t>(width(v.type)), "attribute '", v.name, "': ",
            shout(name_of(v.type)), " needs ", width(v.type), " default values");
}

void validate(const Node& v) {
    require(!blank(v.id), "node id is blank");
    require(v.inputs.size() == static_cast<std::size_t>(arity(v.op)), "node '", v.id, "': ", name_of(v.op), " takes ",
            arity(v.op), " inputs, got ", v.inputs.size());
    const bool needs = v.op == Op::read || v.op == Op::write;
    require(needs == (v.attribute.has_value() && !blank(*v.attribute)), "node '", v.id,
            "': only read/write name an attribute");
    require(v.op != Op::constant || v.values.size() == 1 || v.values.size() == 3, "node '", v.id,
            "': const takes 1 or 3 values");
    if (v.op == Op::curve) {
        require(v.values.size() >= 2 && v.values.size() % 2 == 0, "node '", v.id, "': curve takes t, v pairs");
        for (std::size_t k = 2; k < v.values.size(); k += 2) {
            require(!(v.values[k] < v.values[k - 2]), "node '", v.id, "': curve keys must ascend in t");
        }
    }
    for (const float value : v.values) require(std::isfinite(value), "node '", v.id, "': values must be finite");
}

void validate(const Module& v) {
    require(!v.builtin || v.nodes.empty(), "module '", v.name, "': a built-in module has no nodes");
    require(v.builtin || !v.nodes.empty(), "module '", v.name, "': a custom module needs nodes");
    std::set<std::string> seen;
    for (const Node& n : v.nodes) {
        validate(n);
        for (const std::string& input : n.inputs) {
            require(seen.contains(input), "module '", v.name, "': node '", n.id, "' reads '", input,
                    "', which is not an earlier node");
        }
        require(seen.insert(n.id).second, "module '", v.name, "': duplicate node id '", n.id, "'");
        require(n.op != Op::collide && n.op != Op::trail, "module '", v.name, "': ", name_of(n.op), " is built-in only");
    }
}

void validate(const Graph& v) {
    require(v.version == kGraphVersion, "unsupported FX graph version ", v.version, " (this engine reads ", kGraphVersion,
            ")");
    std::set<Stage> stages;
    for (const StageStack& s : v.stages) {
        each(s.modules);
        require(stages.insert(s.stage).second, "stage ", shout(name_of(s.stage)), " listed twice");
    }
    std::set<std::string> names;
    for (const Attribute& a : v.attributes) {
        validate(a);
        require(names.insert(a.name).second, "attribute '", a.name, "' declared twice");
    }
}

// ---- effects -------------------------------------------------------------------------------------

void validate(const Range& v) {
    require(finite({v.min, v.max}), "range must be finite: ", v.min, "..", v.max);
    require(v.max >= v.min, "range max < min: ", v.min, "..", v.max);
}

void validate(const SizeKey& v) {
    require(v.t >= 0.F && v.t <= 1.F, "size key t must be in [0, 1]: ", v.t);
    require(v.scale >= 0.F && std::isfinite(v.scale), "size key scale must be finite and >= 0: ", v.scale);
}

void validate(const ColorKey& v) { require(v.t >= 0.F && v.t <= 1.F, "colour key t must be in [0, 1]: ", v.t); }

void validate(const SubEmitter& v) {
    if (v.trigger == Trigger::trail) {
        require(v.rate > 0.F && std::isfinite(v.rate), "sub-emitter needs a positive rate");
    } else {
        require(v.count >= 1, "sub-emitter needs count >= 1");
    }
    require(std::isfinite(v.inherit), "inheritVelocity must be finite");
}

void validate(const Effect& v) {
    const std::string& name = v.name;
    require(!blank(name), "effect name is blank");
    for (const Range* r : {&v.lifetime, &v.speed, &v.start_size, &v.end_size, &v.rotation, &v.spin}) validate(*r);
    each(v.size_keys);
    each(v.color_keys);
    each(v.sub_emitters);
    require(v.lifetime.min > 0.F, name, ": lifetime must be > 0");
    require(v.rate >= 0.F && std::isfinite(v.rate), name, ": rate must be finite and >= 0");
    require(!(v.radius < 0.F || v.half[0] < 0.F || v.half[1] < 0.F || v.half[2] < 0.F), name,
            ": shape extents must be >= 0");
    require(!(v.start_size.min < 0.F || v.end_size.min < 0.F), name, ": sizes must be >= 0");
    require(!(v.spread < 0.F || v.spread > 180.F), name, ": spread must be in [0, 180] degrees");
    require(!(v.drag < 0.F), name, ": drag must be >= 0");
    require(v.softness >= 0.F && v.stretch >= 0.F && v.lod_distance >= 0.F, name,
            ": softness, stretch and lodDistance must be >= 0");
    require(v.max_live >= 0, name, ": maxLive must be >= 0");
    unit(name, "colorJitter", v.color_jitter);
    unit(name, "fadeIn", v.fade_in);
    unit(name, "fadeOut", v.fade_out);
    unit(name, "additive", v.additive);
    unit(name, "bounce", v.bounce);
    unit(name, "friction", v.friction);
    require(v.textures.size() <= kMaxTextures, name, ": at most ", kMaxTextures, " textures");
    for (const std::string& t : v.textures) require(!blank(t), name, ": blank texture name");
    require(v.sprite != Sprite::texture || !v.textures.empty(), name, ": a texture sprite needs at least one texture");
    ascending(name, "colorKeys", v.color_keys);
    ascending(name, "sizeKeys", v.size_keys);
    require(v.sub_emitters.size() <= kMaxSubEmitters, name, ": at most ", kMaxSubEmitters, " sub-emitters");
    if (v.graph) validate(*v.graph);
}

// ---- systems -------------------------------------------------------------------------------------

ParameterType parameter_of(Target target) {
    switch (target) {
        case Target::tint: case Target::light_color: return ParameterType::color;
        case Target::direction: case Target::offset: return ParameterType::vector;
        default: return ParameterType::scalar;
    }
}

bool per_emitter(Target target) { return target <= Target::offset; }

void validate(const Emitter& v) {
    require(!blank(v.name), "emitter name is blank");
    require(finite(v.offset), v.name, ": offset must be finite");
    require(v.delay >= 0.F && v.interval >= 0.F && finite({v.delay, v.interval}), v.name,
            ": delay and interval must be finite and >= 0");
    require(v.duration >= 0.F, v.name, ": duration must be >= 0 (or FOREVER)");
    require(v.loops >= 0 && v.burst >= 0, v.name, ": loops and burst must be >= 0");
    require(v.loops != 0 || v.duration + v.interval > 0.F, v.name,
            ": an endlessly looping emitter needs duration + interval > 0");
    for (const float scale : {v.rate_scale, v.size_scale, v.speed_scale}) {
        require(scale >= 0.F && std::isfinite(scale), v.name, ": scales must be finite and >= 0");
    }
    require(!v.direction || finite(*v.direction), v.name, ": direction must be finite (or NaN = the effect's)");
}

void validate(const Parameter& v) {
    require(!blank(v.name), "parameter name is blank");
    require(finite({v.value[0], v.value[1], v.value[2], v.value[3]}), v.name, ": default must be finite");
}

void validate(const Binding& v) {
    require(per_emitter(v.target) || !v.emitter, shout(name_of(v.target)),
            " is system-wide: a binding to it names no emitter");
    require(finite({v.scale, v.bias}), "binding scale and bias must be finite");
}

void validate(const EventHandler& v) {
    require(!blank(v.source), "event handler source is blank");
    require(v.count >= 0, "event handler count must be >= 0");
    require(v.chance >= 0.F && v.chance <= 1.F && std::isfinite(v.inherit),
            "event handler chance must be in [0, 1] and inherit finite");
    const auto given = [](const std::optional<std::string>& s) { return s.has_value() && !blank(*s); };
    require(given(v.spawn_into) || given(v.forward) || given(v.sound), "event handler on '", v.source, "' does nothing");
}

void validate(const LightKey& v) {
    require(v.time >= 0.F && finite({v.time, v.value}), "light key must have a finite time >= 0 and a finite value");
}

void validate(const Light& v) {
    each(v.keys);
    require(v.intensity >= 0.F && v.radius >= 0.F && finite({v.intensity, v.radius}),
            "light intensity and radius must be finite and >= 0");
    require(v.flicker >= 0.F && v.flicker <= 1.F && v.flicker_hz >= 0.F && std::isfinite(v.flicker_hz),
            "light flicker must be in [0, 1] and flickerHz >= 0");
    for (std::size_t i = 1; i < v.keys.size(); i++) {
        require(v.keys[i].time >= v.keys[i - 1].time, "light keys must be in ascending time order");
    }
    require(!v.loop_keys || (!v.keys.empty() && v.keys.back().time > 0.F), "looping light keys need a last key after 0 s");
}

void validate(const Sound& v) {
    const auto given = [](const std::optional<std::string>& s) { return s.has_value() && !blank(*s); };
    require(!blank(v.event), "sound event cannot be blank");
    require(given(v.file) != given(v.resource), "sound def for event '", v.event,
            "' must carry exactly one of an embedded file or a resource path (got file=", v.file.value_or("null"),
            ", resource=", v.resource.value_or("null"), ")");
    require(!given(v.file) || v.checksum.has_value(), "embedded sound def for event '", v.event,
            "' requires a checksum (use \"\" for tool-side stubs)");
    require(v.volume > 0.F, "sound volume must be > 0, got ", v.volume);
    require(v.pitch_min > 0.F && !(v.pitch_max < v.pitch_min),
            "sound pitch range must satisfy 0 < pitchMin <= pitchMax, got [", v.pitch_min, ", ", v.pitch_max, "]");
}

void validate(const Cue& v) {
    require(!blank(v.sound), "sound cue names no sound");
    require((v.trigger == CueTrigger::emitter_start) == v.emitter.has_value(),
            "only an EMITTER_START cue names an emitter");
    require(v.volume > 0.F && std::isfinite(v.volume), "sound cue volume must be finite and > 0");
}

void validate(const System& v) {
    const std::string& name = v.name;
    require(!blank(name), "FX system name is blank");
    each(v.emitters);
    each(v.parameters);
    each(v.bindings);
    each(v.handlers);
    if (v.light) validate(*v.light);
    each(v.sounds);
    each(v.cues);
    require(!v.emitters.empty() && v.emitters.size() <= kMaxEmitters, name, ": needs 1..", kMaxEmitters, " emitters");
    std::set<std::string> emitters;
    for (const Emitter& e : v.emitters) {
        require(emitters.insert(e.name).second, name, ": duplicate emitter '", e.name, "'");
    }
    require(v.parameters.size() <= kMaxParameters, name, ": at most ", kMaxParameters, " parameters");
    std::map<std::string, ParameterType> parameters;
    for (const Parameter& p : v.parameters) {
        require(parameters.emplace(p.name, p.type).second, name, ": duplicate parameter '", p.name, "'");
    }
    for (const Binding& b : v.bindings) {
        const auto p = parameters.find(b.parameter);
        require(p != parameters.end(), name, ": binding names unknown parameter '", b.parameter, "'");
        require(p->second == parameter_of(b.target), name, ": ", shout(name_of(b.target)), " takes a ",
                shout(name_of(parameter_of(b.target))), " parameter, '", b.parameter, "' is ", shout(name_of(p->second)));
        require(!b.emitter || emitters.contains(*b.emitter), name, ": binding names unknown emitter '",
                b.emitter.value_or(""), "'");
        require(v.light || (b.target != Target::light_intensity && b.target != Target::light_color), name, ": ",
                shout(name_of(b.target)), " binding but the system has no light");
    }
    for (const EventHandler& h : v.handlers) {
        require(h.trigger == EventTrigger::custom || emitters.contains(h.source), name,
                ": event handler listens to unknown emitter '", h.source, "'");
        require(!h.spawn_into || emitters.contains(*h.spawn_into), name, ": event handler spawns into unknown emitter '",
                h.spawn_into.value_or(""), "'");
    }
    // With definitions present, every sound named must be one of them: typos fail at load, not in game.
    std::set<std::string> events;
    for (const Sound& s : v.sounds) events.insert(s.event);
    const auto check_sound = [&](const std::string& sound) {
        require(events.empty() || events.contains(sound), name, ": sound '", sound, "' is not in the system's sounds");
    };
    for (const Cue& c : v.cues) {
        require(!c.emitter || emitters.contains(*c.emitter), name, ": sound cue names unknown emitter '",
                c.emitter.value_or(""), "'");
        check_sound(c.sound);
    }
    for (const EventHandler& h : v.handlers) {
        if (h.sound) check_sound(*h.sound);
    }
}

System single(const Effect& effect, std::int32_t burst) {
    Emitter e;
    e.name = effect.name;
    e.effect = effect.name;
    if (!(effect.rate > 0.F)) {
        e.burst = burst;
        e.duration = 0.F;
    }
    System out;
    out.name = effect.name;
    out.emitters.push_back(std::move(e));
    return out;
}

// ---- documents ----------------------------------------------------------------------------------

void validate(const EmbeddedSprite& v) { require(!blank(v.name), "sprite name is blank"); }

void validate(const Document& v) {
    validate(v.system);
    validate_files(v);
    const std::string& name = v.system.name;
    std::set<std::string> names;
    for (const Effect& e : v.effects) {
        validate(e);
        require(names.insert(e.name).second, name, ": two different effects are named '", e.name, "'");
    }
    for (const Emitter& e : v.system.emitters) {
        require(names.contains(e.effect), name, ": emitter '", e.name, "' plays effect '", e.effect,
                "', which is not in 'effects'");
    }
}

void validate_files(const Document& v) {
    const std::string& name = v.system.name;
    std::set<std::string> sprites;
    for (const EmbeddedSprite& s : v.sprites) {
        validate(s);
        require(sprites.insert(s.name).second, name, ": sprite '", s.name, "' embedded twice");
    }
    std::set<std::string> used;
    for (const Sound& s : v.system.sounds) {
        if (!s.embedded()) continue;
        require(is_sound_path(*s.file), name, ": embedded sound '", *s.file, "' must live under ", kSounds);
        require(v.sounds.contains(*s.file), name, ": sound '", s.event, "' embeds '", *s.file,
                "' but the document has no such file");
        used.insert(*s.file);
    }
    for (const auto& [path, bytes] : v.sounds) {
        require(used.contains(path), name, ": sound file '", path, "' is not used by any sound definition");
    }
    for (const auto& [path, bytes] : v.extra) {
        check_entry_name(path);
        require(!is_reserved(path), name, ": extra file '", path,
                "' is in the format's own space (manifest, system, graphs/, textures/, sounds/)");
    }
}

}  // namespace cenda::omformat::omfx
