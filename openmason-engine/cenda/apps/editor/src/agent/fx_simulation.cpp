#include "agent/fx_simulation.hpp"

#include "agent/args.hpp"
#include "agent/json_text.hpp"
#include "fx/timeline.hpp"
#include "value.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace mason::editor::agent {

namespace omfx = fx::omfx;

namespace {

constexpr float kMostSeconds = 120, kStep = 1.f / 60;
constexpr int kBudget = 60'000, kInstances = 4096;

int check(int status) {
    if (status < 0) throw std::runtime_error(mfx_last_error());
    return status;
}

int rounded(float v) { return static_cast<int>(std::floor(static_cast<double>(v) + 0.5)); }
float real(const Value& v) { return static_cast<float>(v.as_number(0)); }

// --- Arguments ---

std::uint32_t color_of(const std::string& name, const Value& v) {
    if (v.string()) return omfx::parse_color(*v.string());
    const Array* const a = v.array();
    if (!a || a->size() != 4) throw Refusal("parameter '" + name + "' is a colour: pass \"#RRGGBB[AA]\" or [r,g,b,a]");
    std::uint32_t out = 0;
    for (const Value& part : *a) out = out << 8 | static_cast<std::uint32_t>(std::clamp(rounded(real(part) * 255.f), 0, 255));
    return out;
}

std::array<float, 4> value_of(const omfx::Parameter& p, const Value& v) {
    switch (p.type) {
        case omfx::ParameterType::scalar:
            if (!v.is_number()) throw Refusal("parameter '" + p.name + "' is a float: pass a number");
            return {real(v)};
        case omfx::ParameterType::vector: {
            const Array* const a = v.array();
            if (!a || a->size() != 3) throw Refusal("parameter '" + p.name + "' is a vector: pass [x,y,z]");
            return {real((*a)[0]), real((*a)[1]), real((*a)[2])};
        }
        case omfx::ParameterType::color: break;
    }
    return fx::unpack_color(color_of(p.name, v));
}

// --- A run ---

class Run {
public:
    Run(const omfx::Document& d, const FxRunOptions& o) : d_(d), o_(o), particles_(mfx_system_create(kBudget, o.seed), mfx_system_destroy) {
        if (!particles_) throw std::runtime_error(mfx_last_error());
        if (o.floor) {
            floor_ = static_cast<int>(std::floor(*o.floor));
            const auto heights = [](void* top, const std::int32_t*, const std::int32_t* y, const std::int32_t*, std::int32_t count, float* out) {
                for (int i = 0; i < count; ++i) out[i] = y[i] < *static_cast<const int*>(top) ? 1.f : 0.f;
            };
            check(mfx_system_collider(particles_.get(), heights, &floor_));
        }
        world_.reset(mfx_world_create(particles_.get(), kInstances));
        if (!world_) throw std::runtime_error(mfx_last_error());
        ready_ = fx::make_ready(particles_.get(), world_.get(), d);
        slot_ = check(mfx_world_play(world_.get(), ready_.system, o.at[0], o.at[1], o.at[2]));
        set_parameters();
        peaks_.assign(d.effects.size(), 0);
    }

    FxRun play() {
        auto raises = o_.raises;
        std::ranges::stable_sort(raises, {}, &FxRunOptions::Raise::time);
        auto raise_next = raises.begin();
        const int steps = std::max(1, rounded(o_.seconds / kStep)), every = std::max(1, steps / o_.samples);
        std::optional<float> finished;
        bool stopped = false;
        int peak = 0;
        float peak_at = 0;
        Array timeline;
        for (int step = 1; step <= steps; ++step) {
            const float t = static_cast<float>(step) * kStep;
            for (; raise_next != raises.end() && raise_next->time <= t; ++raise_next) raise(raise_next->event);
            if (!stopped && o_.stop_at && t >= *o_.stop_at) {
                check(mfx_instance_stop(world_.get(), slot_, o_.stop_fade));
                stopped = true;
            }
            for (int phase = MFX_PHASE_START; phase <= MFX_PHASE_RETIRE; ++phase) listen(check(mfx_world_phase(world_.get(), phase, kStep)));
            const int live = info().live;
            if (live > peak) peak = live, peak_at = t;
            for (std::size_t i = 0; i < peaks_.size(); ++i) peaks_[i] = std::max(peaks_[i], live_of(d_.effects[i]));
            if (!finished && !alive()) finished = t;
            if (step % every == 0 || step == steps) timeline.push_back(sample(t));
        }

        Fields out;
        out.add("id", d_.system.name).add("seconds", exact(o_.seconds));
        if (finished) out.add("finishedAt", thousandths(static_cast<double>(*finished)));
        else out.add("stillRunning", std::isinf(fx::length_of(d_.system)) && !stopped ? "endless: runs until stopped" : "yes");
        out.add("peakLive", peak).add("peakAt", thousandths(static_cast<double>(peak_at))).add("spawned", info().spawned);
        Object peaks;
        for (std::size_t i = 0; i < peaks_.size(); ++i) peaks.emplace_back(d_.effects[i].name, peaks_[i]);
        out.add("peakByEffect", std::move(peaks)).add("timeline", std::move(timeline));
        if (!events_.empty()) {
            Object all;
            for (const Heard& e : events_) all.emplace_back(e.name, Object{{"count", e.count}, {"first", Array{thousandths(e.first[0]), thousandths(e.first[1]), thousandths(e.first[2])}}});
            out.add("hostEvents", std::move(all));
        }
        if (!sounds_.empty()) {
            Object all;
            for (const Heard& s : sounds_) all.emplace_back(s.name, s.count);
            out.add("sounds", std::move(all));
        }
        out.add("warnings", warnings());
        check(mfx_instance_release(world_.get(), slot_));
        check(mfx_system_collider(particles_.get(), nullptr, nullptr));  // it asks this
        return {particles_, out};
    }

private:
    struct Heard {
        std::string name;
        int count = 0;
        std::array<double, 3> first{};
    };
    static void hear(std::vector<Heard>& all, const std::string& name, const mfx_output& o) {
        auto it = std::ranges::find(all, name, &Heard::name);
        if (it == all.end()) it = all.insert(all.end(), Heard{name, 0, {o.x, o.y, o.z}});
        ++it->count;
    }

    void set_parameters() {
        if (o_.parameters.is_null()) return;
        if (!o_.parameters.object()) throw Refusal("'params' must be an object {name: value}");
        const auto& known = d_.system.parameters;
        for (const auto& [name, value] : *o_.parameters.object()) {
            const auto p = std::ranges::find(known, name, &omfx::Parameter::name);
            if (p == known.end()) {
                std::vector<std::string> names;
                for (const omfx::Parameter& q : known) names.push_back(q.name);
                throw unknown_entity("parameter", name, names, "fx_get");
            }
            const auto v = value_of(*p, value);
            check(mfx_instance_set(world_.get(), slot_, static_cast<int>(p - known.begin()), v[0], v[1], v[2], v[3]));
        }
    }

    void raise(const std::string& event) {
        const auto& all = d_.system.handlers;
        const auto h = std::ranges::find_if(all, [&](const omfx::EventHandler& e) { return e.trigger == omfx::EventTrigger::custom && e.source == event; });
        if (h != all.end()) check(mfx_instance_raise(world_.get(), slot_, static_cast<int>(h - all.begin())));
        else if (!std::ranges::contains(unheard_, event)) unheard_.push_back(event);
    }

    void listen(int outputs) {
        const mfx_output* const all = mfx_world_outputs(world_.get());
        for (int i = 0; i < outputs; ++i) {
            const auto index = static_cast<std::size_t>(all[i].index);
            if (all[i].kind == MFX_CUE) hear(sounds_, d_.system.cues.at(index).sound, all[i]);
            else if (all[i].kind == MFX_EVENT) hear(events_, d_.system.handlers.at(index).forward.value_or(""), all[i]);
            else hear(sounds_, d_.system.handlers.at(index).sound.value_or(""), all[i]);
        }
    }

    mfx_system_info info() const {
        mfx_system_info out{};
        check(mfx_system_get(particles_.get(), &out));
        return out;
    }
    bool alive() const {
        mfx_instance now{};
        check(mfx_instance_get(world_.get(), slot_, &now));
        return (now.flags & MFX_INSTANCE_ALIVE) != 0;
    }
    int live_of(const omfx::Effect& e) const { return mfx_system_effect_live(particles_.get(), ready_.effects.at(e.name)); }

    Value sample(float t) const {
        Fields out;
        const int live = info().live;
        out.add("t", thousandths(static_cast<double>(t))).add("live", live);
        if (d_.effects.size() > 1) {
            Object by;
            for (const omfx::Effect& e : d_.effects) {
                if (const int n = live_of(e); n > 0) by.emplace_back(e.name, n);
            }
            out.add("byEffect", std::move(by));
        }
        if (const auto box = fx::bounds_of(particles_.get())) {
            const auto corner = [](const std::array<double, 3>& c) { return Array{thousandths(c[0]), thousandths(c[1]), thousandths(c[2])}; };
            out.add("min", corner(box->low)).add("max", corner(box->high));
        }
        if (d_.system.light) {
            const mfx_light* lights = nullptr;
            float brightest = 0;
            for (int i = check(mfx_world_lights(world_.get(), &lights)) - 1; i >= 0; --i) brightest = std::max(brightest, lights[i].intensity);
            out.add("light", thousandths(static_cast<double>(brightest)));
        }
        return out;
    }

    Array warnings() const {
        Array out;
        for (const omfx::Emitter& e : d_.system.emitters) {
            const auto effect = std::ranges::find(d_.effects, e.effect, &omfx::Effect::name);
            if (peaks_[static_cast<std::size_t>(effect - d_.effects.begin())] > 0) continue;
            const bool only_events = e.burst == 0 && e.rate_scale == 0;
            std::string line = "emitter '" + e.name + "' never had a live particle";
            if (only_events) line += " (event-only: no event spawned into it)";
            else if (e.delay > 0) line += " (delay " + mason::ui::java_text(e.delay) + " s: run longer?)";
            out.emplace_back(std::move(line));
        }
        const mfx_system_info all = info();
        if (all.dropped > 0) out.push_back(std::to_string(all.dropped) + " spawns refused by the " + std::to_string(kBudget) + "-particle budget");
        mfx_world_info world{};
        check(mfx_world_get(world_.get(), &world));
        if (all.events_dropped > 0 || world.events_dropped > 0) {
            out.push_back(std::to_string(all.events_dropped + world.events_dropped) + " sub-emitter/FX events dropped (event queue full)");
        }
        for (const std::string& name : unheard_) out.push_back("raise '" + name + "' has no CUSTOM handler in this system");
        return out;
    }

    const omfx::Document& d_;
    const FxRunOptions& o_;
    int floor_ = 0;
    std::shared_ptr<mfx_system> particles_;
    Handle<mfx_world, mfx_world_destroy> world_;  // goes first
    fx::ReadyFx ready_;
    int slot_ = 0;
    std::vector<int> peaks_;  // of the effects
    std::vector<Heard> events_, sounds_;
    std::vector<std::string> unheard_;
};

}  // namespace

double thousandths(double v) { return std::floor(v * 1000 + 0.5) / 1000; }

FxRunOptions FxRunOptions::of(const Value& args, float usual_seconds) {
    FxRunOptions o;
    const auto real_or = [&](std::string_view key, float usual) { return static_cast<float>(number_of(args, key).value_or(static_cast<double>(usual))); };
    o.seconds = real_or("seconds", usual_seconds);
    if (const auto at = floats_of(args, "at")) {
        if (at->size() != 3) throw Refusal("'at' must be [x, y, z]");
        std::ranges::copy(*at, o.at.begin());
    }
    if (flag_or(args, "no_floor", false)) o.floor.reset();
    else o.floor = real_or("floor", 0);
    if (const Value& all = args["raise"]; !all.is_null()) {
        if (!all.array()) throw Refusal("'raise' must be [{t, name}, ...]");
        for (const Value& r : *all.array()) {
            if (!r["name"].string()) throw Refusal("every 'raise' entry needs a 'name' (and 't' seconds)");
            o.raises.push_back({real(r["t"]), *r["name"].string()});
        }
    }
    o.parameters = args["params"];
    if (!args["stop_at"].is_null()) o.stop_at = real(args["stop_at"]);
    o.stop_fade = real_or("stop_fade", 0);
    o.samples = std::clamp(int_or(args, "samples", 8), 1, 60);
    o.seed = static_cast<std::uint64_t>(static_cast<std::int64_t>(int_or(args, "seed", 1)));
    if (!(o.seconds > 0) || o.seconds > kMostSeconds) throw Refusal("seconds must be in (0, 120.0]");
    return o;
}

FxRun run_fx(const omfx::Document& d, const FxRunOptions& options) { return Run(d, options).play(); }

}  // namespace mason::editor::agent
