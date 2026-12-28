#include "fx_world.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace mason::particles {

using omfx::Target;

namespace {

// Start time of a track's next cycle, infinity when it has no more.
double next_start(const Instance::Track& t, const CompiledFx::Track& fx) {
    if (fx.loops != 0 && t.cycle >= fx.loops) return std::numeric_limits<double>::infinity();
    const auto delay = static_cast<double>(fx.source.delay);
    if (t.cycle == 0) return delay;
    return delay + static_cast<double>(t.cycle) * (static_cast<double>(fx.source.duration) + static_cast<double>(fx.source.interval));
}

float clamp01(float v) { return v < 0.F ? 0.F : min_of(v, 1.F); }

uint32_t multiply(uint32_t rgba, const std::array<float, 4>& by) {
    uint32_t out = 0;
    for (unsigned c = 0; c < 4; c++) {
        const unsigned shift = 24 - c * 8;
        out |= static_cast<uint32_t>(round_int(static_cast<float>((rgba >> shift) & 0xFFU) * clamp01(by[c]))) << shift;
    }
    return out;
}

float curve_at(const omfx::Light& light, double age) {
    const std::vector<omfx::LightKey>& keys = light.keys;
    if (keys.empty()) return 1.F;
    double t = age;
    if (light.loop_keys) {
        const auto period = static_cast<double>(keys.back().time);
        t = age - period * std::floor(age / period);
    }
    if (t <= static_cast<double>(keys.front().time)) return keys.front().value;
    for (size_t i = 1; i < keys.size(); i++) {
        const omfx::LightKey &a = keys[i - 1], &b = keys[i];
        if (t > static_cast<double>(b.time)) continue;
        const float span = b.time - a.time;
        if (span <= 0.F) return b.value;
        return a.value + (b.value - a.value) * static_cast<float>((t - static_cast<double>(a.time)) / static_cast<double>(span));
    }
    return keys.back().value;
}

// 1 down to 1 - depth, smoothly and differently for every instance.
float flicker(const Instance& instance, float depth, float hz) {
    if (depth <= 0.F || hz <= 0.F) return 1.F;
    const auto hash = [&](int64_t i) {
        uint64_t h = static_cast<uint64_t>(i) * 0x9E3779B97F4A7C15U
                     + static_cast<uint64_t>(int64_t{instance.seed}) * 0xC2B2AE3D27D4EB4FU;
        h ^= h >> 29U;
        h *= 0xBF58476D1CE4E5B9U;
        h ^= h >> 32U;
        return static_cast<float>(h >> 40U) / static_cast<float>(1U << 24U);
    };
    const double t = instance.time * static_cast<double>(hz);
    const auto i = static_cast<int64_t>(std::floor(t));
    auto f = static_cast<float>(t - static_cast<double>(i));
    f = f * f * (3.F - 2.F * f);
    const float a = hash(i), b = hash(i + 1);
    return 1.F - depth * (a + (b - a) * f);
}

}  // namespace

// ---- systems -------------------------------------------------------------------------------------

CompiledFx::CompiledFx(const omfx::System& system, std::vector<int32_t> effects) : source(system) {
    for (size_t e = 0; e < system.emitters.size(); e++) {
        const omfx::Emitter& m = system.emitters[e];
        Track t{effects[e], m, m.duration == omfx::kForever ? 1 : m.loops, std::nullopt, {}, {}, {}};
        if (m.direction) {
            const auto& d = *m.direction;
            const float length = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            if (length >= 1e-6F) t.direction = Vec3{d[0] / length, d[1] / length, d[2] / length};
        }
        tracks.push_back(std::move(t));
    }
    for (const omfx::Binding& b : system.bindings) {
        bindings.push_back({parameter_of(b.parameter), b.target, b.emitter ? track_of(*b.emitter) : -1, b.scale, b.bias});
    }
    custom.resize(system.handlers.size());
    for (size_t h = 0; h < system.handlers.size(); h++) {
        const omfx::EventHandler& handler = system.handlers[h];
        const auto index = static_cast<int32_t>(h);
        spawn_into.push_back(handler.spawn_into ? track_of(*handler.spawn_into) : -1);
        switch (handler.trigger) {
            case omfx::EventTrigger::death: tracks[static_cast<size_t>(track_of(handler.source))].on_death.push_back(index); break;
            case omfx::EventTrigger::collision:
                tracks[static_cast<size_t>(track_of(handler.source))].on_collision.push_back(index);
                break;
            case omfx::EventTrigger::custom: {
                size_t first = 0;
                while (system.handlers[first].trigger != omfx::EventTrigger::custom || system.handlers[first].source != handler.source) {
                    first++;
                }
                custom[first].push_back(index);
                break;
            }
        }
    }
    for (size_t c = 0; c < system.cues.size(); c++) {
        const omfx::Cue& cue = system.cues[c];
        std::vector<int32_t>& list = cue.trigger == omfx::CueTrigger::play   ? play_cues
                                     : cue.trigger == omfx::CueTrigger::stop ? stop_cues
                                                                             : tracks[static_cast<size_t>(track_of(*cue.emitter))].start_cues;
        list.push_back(static_cast<int32_t>(c));
    }
}

int32_t CompiledFx::track_of(const std::string& emitter) const {
    for (size_t e = 0; e < source.emitters.size(); e++) {
        if (source.emitters[e].name == emitter) return static_cast<int32_t>(e);
    }
    return -1;
}

int32_t CompiledFx::parameter_of(const std::string& name) const {
    for (size_t p = 0; p < source.parameters.size(); p++) {
        if (source.parameters[p].name == name) return static_cast<int32_t>(p);
    }
    return -1;
}

// ---- instances -----------------------------------------------------------------------------------

float Instance::emission() const {
    if (!stopping) return 1.F;
    return fade_total > 0.F ? max_of(0.F, fade_left / fade_total) : 0.F;
}

void Instance::end_tracks() {
    for (Track& t : tracks) {
        t.active = false;
        t.done = true;
    }
    tracks_done = true;
}

World::World(System& system, int32_t max_instances) : system_(system), max_instances_(static_cast<size_t>(max_instances)) {
    if (system.world() != nullptr) throw std::logic_error("this particle system is already driven by another FxWorld");
    events_.reserve(kFxEventCapacity);
    system.set_world(this);
}

World::~World() {
    system_.set_world(nullptr);
    system_.clear_owners();
}

int32_t World::compile(const omfx::System& fx, std::vector<int32_t> effects) {
    omfx::validate(fx);
    if (effects.size() != fx.emitters.size()) throw std::invalid_argument(fx.name + ": one effect id per emitter");
    for (const int32_t e : effects) {
        if (e < 0 || e >= system_.effect_count()) throw std::invalid_argument(fx.name + ": no such effect");
    }
    auto compiled = std::make_unique<CompiledFx>(fx, std::move(effects));
    most_tracks_ = std::max(most_tracks_, fx.emitters.size());
    most_parameters_ = std::max(most_parameters_, fx.parameters.size());
    const auto free = std::find(fx_.begin(), fx_.end(), nullptr);
    if (free != fx_.end()) {
        *free = std::move(compiled);
        return static_cast<int32_t>(free - fx_.begin());
    }
    fx_.push_back(std::move(compiled));
    return static_cast<int32_t>(fx_.size()) - 1;
}

const CompiledFx* World::fx(int32_t id) const {
    return id >= 0 && static_cast<size_t>(id) < fx_.size() ? fx_[static_cast<size_t>(id)].get() : nullptr;
}

Instance* World::instance(int32_t slot) {
    return slot >= 0 && static_cast<size_t>(slot) < instances_.size() ? instances_[static_cast<size_t>(slot)].get() : nullptr;
}

int32_t World::play(int32_t id, Point at) {
    if (active_.size() >= max_instances_) {
        plays_refused++;
        return -1;
    }
    if (free_.empty()) {
        free_.push_back(static_cast<int32_t>(instances_.size()));
        instances_.push_back(std::make_unique<Instance>());
        instances_.back()->slot = free_.back();
        free_.reserve(instances_.capacity());
        active_.reserve(instances_.capacity());
    }
    Instance& i = *instances_[static_cast<size_t>(free_.back())];
    free_.pop_back();
    const CompiledFx& fx = *fx_[static_cast<size_t>(id)];
    i.fx = id;
    i.in_use = i.retained = true;
    i.started = i.stopping = i.tracks_done = i.stopped = false;
    i.fade_total = i.fade_left = 0.F;
    i.at = at;
    i.time = 0;
    i.live = 0;
    seeds_ += 0x9E3779B9U;
    i.seed = static_cast<int32_t>(seeds_);
    i.tracks.reserve(most_tracks_);
    i.parameters.reserve(most_parameters_);
    i.tracks.assign(fx.tracks.size(), {});
    i.parameters.clear();
    for (const omfx::Parameter& p : fx.source.parameters) i.parameters.push_back(p.value);
    resolve(i);
    active_.push_back(i.slot);
    return i.slot;
}

// The emitters' values and the system's outputs under the parameters.
void World::resolve(Instance& i) {
    const CompiledFx& fx = fx_of(i);
    for (size_t e = 0; e < fx.tracks.size(); e++) {
        const omfx::Emitter& m = fx.tracks[e].source;
        Instance::Track& t = i.tracks[e];
        t.rate = m.rate_scale;
        t.burst = 1.F;
        t.size = m.size_scale;
        t.speed = m.speed_scale;
        t.tint = m.tint;
        t.direction = fx.tracks[e].direction;
        t.offset = {m.offset[0], m.offset[1], m.offset[2]};
    }
    if (const auto& light = fx.source.light) {
        i.light_intensity = light->intensity;
        i.light_color = {static_cast<float>(light->color >> 24U) / 255.F, static_cast<float>((light->color >> 16U) & 0xFFU) / 255.F,
                         static_cast<float>((light->color >> 8U) & 0xFFU) / 255.F};
    }
    i.volume = 1.F;
    for (const CompiledFx::Binding& b : fx.bindings) {
        const std::array<float, 4>& p = i.parameters[static_cast<size_t>(b.parameter)];
        const float k = b.bias + b.scale * p[0];
        const size_t from = b.emitter < 0 ? 0 : static_cast<size_t>(b.emitter);
        const size_t to = b.emitter < 0 ? i.tracks.size() : from + 1;
        const auto scale = [&](float Instance::Track::*value) {
            for (size_t e = from; e < to; e++) i.tracks[e].*value *= max_of(0.F, k);
        };
        switch (b.target) {
            case Target::rate: scale(&Instance::Track::rate); break;
            case Target::burst: scale(&Instance::Track::burst); break;
            case Target::size: scale(&Instance::Track::size); break;
            case Target::speed: scale(&Instance::Track::speed); break;
            case Target::tint:
                for (size_t e = from; e < to; e++) i.tracks[e].tint = multiply(i.tracks[e].tint, p);
                break;
            case Target::direction: {
                const float length = std::sqrt(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]);
                for (size_t e = from; e < to; e++) {
                    if (length < 1e-6F) i.tracks[e].direction.reset();
                    else i.tracks[e].direction = Vec3{p[0] / length, p[1] / length, p[2] / length};
                }
                break;
            }
            case Target::offset:
                for (size_t e = from; e < to; e++) {
                    Vec3& o = i.tracks[e].offset;
                    o = {o.x + p[0] * b.scale, o.y + p[1] * b.scale, o.z + p[2] * b.scale};
                }
                break;
            case Target::light_intensity: i.light_intensity *= k; break;
            case Target::light_color: i.light_color = {i.light_color.x * p[0], i.light_color.y * p[1], i.light_color.z * p[2]}; break;
            case Target::volume: i.volume *= k; break;
        }
    }
    i.dirty = false;
}

// Leaves out the cycles that would have come and gone by now, so that the next frame starts at most one.
void World::catch_up(Instance& i, const CompiledFx& fx, size_t track) {
    Instance::Track& t = i.tracks[track];
    const CompiledFx::Track& f = fx.tracks[track];
    const auto first = static_cast<double>(f.source.delay), duration = static_cast<double>(f.source.duration);
    if (t.done || i.time < first) return;
    const double period = duration + static_cast<double>(f.source.interval);
    int64_t latest = period > 0 && std::isfinite(period) ? static_cast<int64_t>(std::floor((i.time - first) / period)) : 0;
    if (f.loops != 0 && latest >= f.loops) {
        latest = f.loops - 1;
        if (t.cycle <= latest && first + static_cast<double>(latest) * period + duration <= i.time) {
            t.cycle = f.loops;
            t.active = false;
            t.done = true;
            return;
        }
    }
    if (t.cycle < latest) {
        t.cycle = static_cast<int32_t>(std::min<int64_t>(latest, std::numeric_limits<int32_t>::max() - 1));
        t.active = false;
    }
}

bool World::retarget(Instance& i, int32_t id) {
    const int32_t old_id = i.fx;
    if (old_id == id) return false;
    const CompiledFx &old = fx_of(i), &next = *fx_[static_cast<size_t>(id)];
    std::vector<int32_t> map;
    for (const CompiledFx::Track& t : old.tracks) map.push_back(next.track_of(t.source.name));

    std::vector<Instance::Track> tracks(next.tracks.size());
    for (size_t o = 0; o < map.size(); o++) {
        if (map[o] >= 0) tracks[static_cast<size_t>(map[o])] = i.tracks[o];
    }
    std::vector<std::array<float, 4>> parameters;
    for (const omfx::Parameter& p : next.source.parameters) {
        const int32_t was = old.parameter_of(p.name);
        const bool kept = was >= 0 && old.source.parameters[static_cast<size_t>(was)].type == p.type;
        parameters.push_back(kept ? i.parameters[static_cast<size_t>(was)] : p.value);
    }
    i.fx = id;
    i.tracks.assign(tracks.begin(), tracks.end());
    i.parameters.assign(parameters.begin(), parameters.end());
    for (size_t e = 0; e < i.tracks.size(); e++) catch_up(i, next, e);
    if (!i.stopping) {
        i.tracks_done = std::all_of(i.tracks.begin(), i.tracks.end(), [](const Instance::Track& t) { return t.done; });
        if (!i.tracks_done) i.stopped = false;
    } else if (i.tracks_done) {
        i.end_tracks();
    }
    resolve(i);
    system_.retag_owners(i.slot + 1, map);
    const bool used = std::any_of(active_.begin(), active_.end(), [&](int32_t slot) { return instances_[static_cast<size_t>(slot)]->fx == old_id; });
    if (!used) fx_[static_cast<size_t>(old_id)].reset();  // an editor makes a new one with every edit
    return !used;
}

void World::stop(Instance& i, float fade) {
    fade = max_of(0.F, fade);
    if (i.stopping && fade >= i.fade_left) return;
    i.stopping = true;
    i.fade_total = i.fade_left = fade;
    if (fade <= 0.F) i.end_tracks();
}

void World::stop_all(float fade) {
    for (const int32_t slot : active_) stop(*instances_[static_cast<size_t>(slot)], fade);
}

void World::raise(Instance& i, int32_t handler) {
    for (const int32_t h : fx_of(i).custom[static_cast<size_t>(handler)]) enqueue(i, h, true, i.at, {});
}

// ---- the frame -----------------------------------------------------------------------------------

void World::phase(int32_t which, float dt) {
    outputs.clear();
    if (!(dt > 0.F)) return;
    dt = std::min(dt, kMaxStep);
    switch (which) {
        case MFX_PHASE_START:
            for (const int32_t slot : active_) start_cycles(*instances_[static_cast<size_t>(slot)]);
            system_.flush_events();
            break;
        case MFX_PHASE_STEP:
            system_.update(dt);
            handle_events();
            break;
        case MFX_PHASE_EMIT:
            for (const int32_t slot : active_) advance(*instances_[static_cast<size_t>(slot)], dt);
            system_.flush_events();
            break;
        default: retire_finished();
    }
}

// The cycles due at the frame's start: bursts and start cues.
void World::start_cycles(Instance& i) {
    if (i.dirty) resolve(i);
    const CompiledFx& fx = fx_of(i);
    if (!i.started) {
        i.started = true;
        play_cues(i, fx.play_cues);
    }
    if (i.stopping || i.tracks_done) return;
    for (size_t e = 0; e < i.tracks.size(); e++) {
        Instance::Track& t = i.tracks[e];
        const CompiledFx::Track& f = fx.tracks[e];
        while (!t.done) {
            const double start = next_start(t, f);
            if (start > i.time) break;
            t.cycle_start = start;
            t.cycle++;
            t.active = f.source.duration > 0.F;
            const int32_t n = round_int(static_cast<float>(f.source.burst) * t.burst);
            if (n > 0) {
                spawn(i, e, {i.at.x + static_cast<double>(t.offset.x), i.at.y + static_cast<double>(t.offset.y),
                             i.at.z + static_cast<double>(t.offset.z)}, n, 0.F, {});
            }
            play_cues(i, f.start_cues);
            if (!t.active && f.loops != 0 && t.cycle >= f.loops) t.done = true;
        }
    }
    finish(i);
}

// Emission over the frame, the ends of cycles, a stop's fade, the clock.
void World::advance(Instance& i, float dt) {
    if (i.dirty) resolve(i);
    const CompiledFx& fx = fx_of(i);
    const double t0 = i.time, t1 = t0 + static_cast<double>(dt);
    if (!i.tracks_done) {
        const float emission = i.emission();
        for (size_t e = 0; e < i.tracks.size(); e++) {
            Instance::Track& t = i.tracks[e];
            if (!t.active) continue;
            const CompiledFx::Track& f = fx.tracks[e];
            const double start = t.cycle_start, end = start + static_cast<double>(f.source.duration);
            // A whole frame is exactly dt: a system of one emitter gives what a plain emitter does.
            const float span = start <= t0 && end >= t1 ? dt : static_cast<float>(std::min(end, t1) - std::max(start, t0));
            if (span > 0.F) {
                const float rate = system_.emitter_rate(system_.effect(f.effect), static_cast<float>(t0 - start), dt);
                t.owed += rate * (t.rate * emission) * span;
                const int32_t n = to_int(static_cast<double>(t.owed));
                if (n > 0) {
                    t.owed -= static_cast<float>(n);
                    spawn(i, e, {i.at.x + static_cast<double>(t.offset.x), i.at.y + static_cast<double>(t.offset.y),
                                 i.at.z + static_cast<double>(t.offset.z)}, n, span, {});
                }
            }
            if (end <= t1) {
                t.active = false;
                if (f.loops != 0 && t.cycle >= f.loops) t.done = true;
            }
        }
        if (i.stopping) {
            i.fade_left -= dt;
            if (i.fade_left <= 0.F) {
                i.fade_left = 0.F;
                i.end_tracks();
            }
        }
    }
    i.time = t1;
    finish(i);
}

void World::finish(Instance& i) {
    if (!i.tracks_done && std::all_of(i.tracks.begin(), i.tracks.end(), [](const Instance::Track& t) { return t.done; })) {
        i.tracks_done = true;
    }
    if (i.tracks_done && !i.stopped) {
        i.stopped = true;
        play_cues(i, fx_of(i).stop_cues);
    }
}

void World::retire_finished() {
    for (size_t k = active_.size(); k-- > 0;) {  // backwards: the last one takes a free place
        Instance& i = *instances_[static_cast<size_t>(active_[k])];
        if (i.retained || i.alive()) continue;
        i.in_use = false;
        active_[k] = active_.back();
        active_.pop_back();
        free_.push_back(i.slot);
    }
}

void World::spawn(const Instance& i, size_t track, Point at, int32_t count, float pre_age, Vec3 inherited) {
    const Instance::Track& t = i.tracks[track];
    const int32_t effect = fx_of(i).tracks[track].effect;
    Spawn s;
    s.at = system_.relative(at);
    s.direction = t.direction ? *t.direction : system_.effect(effect).direction;
    s.count = count;
    s.tint = t.tint;
    s.pre_age = pre_age;
    s.inherited = inherited;
    s.owner = ((i.slot + 1) << 8) | static_cast<int32_t>(track);
    s.size_scale = t.size;
    s.speed_scale = t.speed;
    system_.spawn(effect, s);
}

// ---- what the host hears -------------------------------------------------------------------------

void World::put(const Instance& i, int32_t kind, int32_t index, Point at, float volume) {
    outputs.push_back({at.x, at.y, at.z, i.slot, kind, index, volume});
}

void World::play_cues(const Instance& i, const std::vector<int32_t>& cues) {
    for (const int32_t c : cues) {
        put(i, MFX_CUE, c, i.at, fx_of(i).source.cues[static_cast<size_t>(c)].volume * i.volume);
    }
}

void World::enqueue(const Instance& i, int32_t handler, bool at_instance, Point at, Vec3 velocity) {
    const float chance = fx_of(i).source.handlers[static_cast<size_t>(handler)].chance;
    if (chance < 1.F && random_.unit() >= chance) return;
    if (events_.size() == kFxEventCapacity) {
        events_dropped++;
        return;
    }
    events_.push_back({i.slot, handler, at_instance, at, velocity});
}

void World::handle_events() {
    for (const Event& e : events_) {  // spawning adds none: particles report in update() only
        const Instance& i = *instances_[static_cast<size_t>(e.slot)];
        if (!i.in_use) continue;
        const CompiledFx& fx = fx_of(i);
        const auto h = static_cast<size_t>(e.handler);
        if (h >= fx.source.handlers.size()) continue;  // retargeted since
        const omfx::EventHandler& handler = fx.source.handlers[h];
        if (fx.spawn_into[h] >= 0 && handler.count > 0) {
            const auto track = static_cast<size_t>(fx.spawn_into[h]);
            Point at = e.at;
            if (e.at_instance) {
                const Vec3 o = i.tracks[track].offset;
                at = {i.at.x + static_cast<double>(o.x), i.at.y + static_cast<double>(o.y), i.at.z + static_cast<double>(o.z)};
            }
            const float k = handler.inherit;
            spawn(i, track, at, handler.count, 0.F, {e.velocity.x * k, e.velocity.y * k, e.velocity.z * k});
        }
        if (handler.forward) put(i, MFX_EVENT, e.handler, e.at, 1.F);
        if (handler.sound) put(i, MFX_EVENT_SOUND, e.handler, e.at, i.volume);
    }
    events_handled += static_cast<int64_t>(events_.size());
    events_.clear();
    system_.flush_events();
}

void World::lights(std::vector<mfx_light>& out) {
    out.clear();
    for (const int32_t slot : active_) {
        Instance& i = *instances_[static_cast<size_t>(slot)];
        const auto& light = fx_of(i).source.light;
        if (!light || !i.alive()) continue;
        if (i.dirty) resolve(i);
        const float intensity = i.light_intensity * curve_at(*light, i.time) * i.emission() * flicker(i, light->flicker, light->flicker_hz);
        if (intensity <= 0.F) continue;
        out.push_back({i.at.x + static_cast<double>(light->offset[0]), i.at.y + static_cast<double>(light->offset[1]),
                       i.at.z + static_cast<double>(light->offset[2]), i.slot, i.light_color.x, i.light_color.y, i.light_color.z,
                       intensity, light->radius});
    }
}

// ---- what the particle system tells --------------------------------------------------------------

void World::spawned(int32_t owner, int32_t count) { owner_of(owner).live += count; }

void World::died(int32_t owner, Vec3 at, Vec3 velocity) {
    owner_of(owner).live--;
    death_event(owner, at, velocity);
}

void World::death_event(int32_t owner, Vec3 at, Vec3 velocity) {
    const auto e = static_cast<size_t>(owner & 0xFF);
    const Instance& i = owner_of(owner);
    if (e < i.tracks.size()) route(i, fx_of(i).tracks[e].on_death, at, velocity);
}

void World::collided(int32_t owner, Vec3 at, Vec3 velocity) {
    const auto e = static_cast<size_t>(owner & 0xFF);
    const Instance& i = owner_of(owner);
    if (e < i.tracks.size()) route(i, fx_of(i).tracks[e].on_collision, at, velocity);
}

void World::retired(int32_t owner_slot, int32_t count) {
    Instance& i = *instances_[static_cast<size_t>(owner_slot) - 1];
    i.live = std::max(0, i.live - count);
}

void World::cleared() {
    for (const int32_t slot : active_) instances_[static_cast<size_t>(slot)]->live = 0;
    events_.clear();
}

void World::route(const Instance& i, const std::vector<int32_t>& handlers, Vec3 at, Vec3 velocity) {
    if (handlers.empty()) return;
    const Point anchor = system_.anchor();
    const Point world{anchor.x + static_cast<double>(at.x), anchor.y + static_cast<double>(at.y), anchor.z + static_cast<double>(at.z)};
    for (const int32_t h : handlers) enqueue(i, h, false, world, velocity);
}

}  // namespace mason::particles
