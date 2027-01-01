// Effects written in tests of the particle runtime, and a system that knows them by name.
#pragma once

#include "particles/fx_world.hpp"
#include "particles/presets.hpp"
#include "recorded.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace stage {

using namespace mason::particles;
using omfx::Op;

inline constexpr float kDt = 1.F / 60.F;
inline constexpr uint32_t kWhite = 0xFFFFFFFFU;

inline bool near_to(double a, double b, double by) { return std::fabs(a - b) <= by; }

// What throws std::invalid_argument, and what it says; "" when nothing did.
template <class F>
std::string refused(const F& f) {
    try {
        f();
    } catch (const std::exception& e) {
        return *e.what() != 0 ? e.what() : "?";
    }
    return "";
}

// Sits where it is born for `life` seconds and never fades.
inline omfx::Effect still(const std::string& name, float life = 10.F) {
    omfx::Effect e;
    e.name = name;
    e.lifetime = {life, life};
    e.rate = 0.F;
    e.speed = {};
    e.spread = 0.F;
    e.fade_out = 0.F;
    return e;
}
template <class F>
omfx::Effect with(omfx::Effect e, const F& change) {
    change(e);
    return e;
}
inline omfx::Effect launched(omfx::Effect e, float speed, std::array<float, 3> direction) {
    e.speed = {speed, speed};
    e.direction = direction;
    return e;
}
inline omfx::Effect colliding(omfx::Effect e, float bounce, float friction) {
    e.collides = true;
    e.bounce = bounce;
    e.friction = friction;
    return e;
}
inline const omfx::Effect& preset(const std::string& name) {
    const auto& all = effect_presets();
    return *std::find_if(all.begin(), all.end(), [&](const omfx::Effect& e) { return e.name == name; });
}

// Which cells are solid, and how far up.
using Solid = float (*)(int32_t x, int32_t y, int32_t z);
inline float ground(int32_t, int32_t y, int32_t) { return y < 0 ? 1.F : 0.F; }

struct Stage {
    explicit Stage(int32_t capacity, uint64_t seed = 0x5EED0FFA57ULL) : system(capacity, seed) {}
    Stage(const Stage&) = delete;
    Stage& operator=(const Stage&) = delete;

    System system;
    std::map<std::string, int32_t> ids;

    // Compiles an effect, and first the presets it spawns that are not there yet.
    int32_t add(const omfx::Effect& e) {
        std::vector<int32_t> targets;
        for (const omfx::SubEmitter& s : e.sub_emitters) targets.push_back(ids.contains(s.effect) ? ids.at(s.effect) : add(preset(s.effect)));
        return ids[e.name] = system.compile(e, std::move(targets));
    }
    int32_t id(const omfx::Effect& e) { return ids.contains(e.name) ? ids.at(e.name) : add(e); }
    int32_t burst(const omfx::Effect& e, Point at, int32_t count) { return system.burst(id(e), at, nullptr, count, kWhite); }
    int32_t burst(const omfx::Effect& e, Point at, Vec3 direction, int32_t count, uint32_t tint) {
        return system.burst(id(e), at, &direction, count, tint);
    }
    Emitter& emitter(const omfx::Effect& e, Point at = {}) { return *system.emitter(system.create_emitter(id(e), at)); }
    void solid(Solid which) {
        solid_ = which;
        system.set_collider(
            [](void* user, const int32_t* x, const int32_t* y, const int32_t* z, int32_t count, float* heights) {
                for (int32_t i = 0; i < count; i++) heights[i] = static_cast<Stage*>(user)->solid_(x[i], y[i], z[i]);
            },
            this);
    }
    void steps(int count, float dt = kDt) {
        for (int i = 0; i < count; i++) system.update(dt);
    }

    int32_t live() const { return system.live(); }
    int32_t live(const char* effect) const { return system.effect(ids.at(effect)).live; }
    double x(int32_t i) const { return system.anchor().x + value(kPx, i); }
    double y(int32_t i) const { return system.anchor().y + value(kPy, i); }
    double z(int32_t i) const { return system.anchor().z + value(kPz, i); }
    double value(int32_t column, int32_t i) const {
        return static_cast<double>(system.columns[static_cast<size_t>(column)][static_cast<size_t>(i)]);
    }
    uint32_t tint(int32_t i) const { return system.tint[static_cast<size_t>(i)]; }
    const std::string& name(int32_t i) const { return system.effect(system.effect_id[static_cast<size_t>(i)]).source.name; }

private:
    Solid solid_ = nullptr;
};

// ---- systems of effects ----

inline omfx::Emitter plays(const std::string& name, const omfx::Effect& e) {
    omfx::Emitter out;
    out.name = name;
    out.effect = e.name;
    return out;
}
// `count` at once at the start of each of its cycles.
inline omfx::Emitter bursts(const std::string& name, const omfx::Effect& e, int32_t count) {
    omfx::Emitter out = plays(name, e);
    out.burst = count;
    out.duration = 0.F;
    return out;
}
// Only events spawn into it.
inline omfx::Emitter waits(const std::string& name, const omfx::Effect& e) {
    omfx::Emitter out = bursts(name, e, 0);
    out.rate_scale = 0.F;
    return out;
}

struct Show {
    Show(int32_t capacity, int32_t instances = 64) : stage(capacity), world(stage.system, instances) {}
    Stage stage;
    World world;
    std::vector<std::string> told;           // "event boom", "sound hum"
    std::vector<double> told_at;             // by the instance's clock
    std::vector<mfx_output> outputs;

    int32_t compile(const omfx::System& fx, const std::vector<omfx::Effect>& effects) {
        for (const omfx::Effect& e : effects) {
            if (!stage.ids.contains(e.name)) stage.add(e);
        }
        std::vector<int32_t> ids;
        for (const omfx::Emitter& e : fx.emitters) ids.push_back(stage.ids.at(e.effect));
        return world.compile(fx, std::move(ids));
    }
    Instance& play(int32_t fx, Point at = {}) { return *world.instance(world.play(fx, at)); }
    Instance& play(const omfx::System& fx, const std::vector<omfx::Effect>& effects, Point at = {}) { return play(compile(fx, effects), at); }
    Instance& play(const omfx::Document& d, Point at = {}) { return play(d.system, d.effects, at); }

    void frame(float dt = kDt) {
        for (int32_t phase = MFX_PHASE_START; phase <= MFX_PHASE_RETIRE; phase++) {
            world.phase(phase, dt);
            for (const mfx_output& o : world.outputs) {
                const Instance& i = *world.instance(o.slot);
                const omfx::System& fx = world.fx(i.fx)->source;
                const auto at = static_cast<size_t>(o.index);
                told.push_back(o.kind == MFX_EVENT ? "event " + *fx.handlers[at].forward
                                                   : "sound " + (o.kind == MFX_CUE ? fx.cues[at].sound : *fx.handlers[at].sound));
                told_at.push_back(i.time);
                outputs.push_back(o);
            }
        }
    }
    void run(double seconds) {
        for (int i = 0, n = static_cast<int>(std::lround(seconds * 60)); i < n; i++) frame();
    }
    int64_t count(const std::string& what) const { return std::count(told.begin(), told.end(), what); }
    std::vector<mfx_light> lights() {
        std::vector<mfx_light> out;
        world.lights(out);
        return out;
    }
};

// ---- graphs ----

inline omfx::Node node(const char* id, Op op, std::vector<std::string> in = {}, std::vector<float> values = {}) {
    return {id, op, std::move(in), std::move(values), {}};
}
inline omfx::Node number(const char* id, std::vector<float> values) { return node(id, Op::constant, {}, std::move(values)); }
inline omfx::Node reads(const char* id, const char* attribute) { return {id, Op::read, {}, {}, attribute}; }
inline omfx::Node writes(const char* id, const char* attribute, const char* from) { return {id, Op::write, {from}, {}, attribute}; }
inline omfx::Module module(const char* name, std::vector<omfx::Node> nodes) { return {name, {}, std::move(nodes)}; }
inline omfx::Module builtin(const char* name) { return {name, name, {}}; }

// The stage's usual modules with one more, before `next` or at their end.
inline omfx::StageStack stack_with(omfx::Stage stage, omfx::Module m, const char* next = "") {
    std::vector<omfx::Module> all = omfx::default_stack(stage);
    all.insert(std::find_if(all.begin(), all.end(), [&](const omfx::Module& x) { return x.name == next; }), std::move(m));
    return {stage, std::move(all)};
}
inline omfx::Module curl_noise(float strength, float frequency, float drift) {
    return module("curl noise velocity",
                  {reads("p", "position"), reads("age", "age"), number("freq", {frequency}), number("drift", {0.F, drift, 0.F}),
                   node("scroll", Op::mul, {"drift", "age"}), node("ps", Op::mul, {"p", "freq"}), node("sample", Op::add, {"ps", "scroll"}),
                   node("curl", Op::curl, {"sample"}), number("k", {strength}), node("dt", Op::dt), node("kdt", Op::mul, {"k", "dt"}),
                   node("dv", Op::mul, {"curl", "kdt"}), reads("v", "velocity"), node("v2", Op::add, {"v", "dv"}), writes("out", "velocity", "v2")});
}
inline omfx::Module attractor(float x, float y, float z, float strength) {
    return module("attractor", {reads("p", "position"), number("c", {x, y, z}), node("d", Op::sub, {"c", "p"}), node("dir", Op::normalize, {"d"}),
                                number("k", {strength}), node("dt", Op::dt), node("kdt", Op::mul, {"k", "dt"}), node("dv", Op::mul, {"dir", "kdt"}),
                                reads("v", "velocity"), node("v2", Op::add, {"v", "dv"}), writes("out", "velocity", "v2")});
}
inline omfx::Module pulsing_rate(float hz) {
    return module("pulsing rate", {reads("age", "emitterAge"), number("w", {static_cast<float>(2 * 3.14159265358979323846) * hz}),
                                   node("phase", Op::mul, {"age", "w"}), node("s", Op::sin, {"phase"}), number("half", {0.5F}),
                                   node("hs", Op::mul, {"s", "half"}), node("m", Op::add, {"hs", "half"}), reads("rate", "spawnRate"),
                                   node("r", Op::mul, {"rate", "m"}), writes("out", "spawnRate", "r")});
}

inline int finish(const char* test) {
    if (recorded::failures == 0) std::printf("%s: ok\n", test);
    return recorded::failures == 0 ? 0 : 1;
}

}  // namespace stage
