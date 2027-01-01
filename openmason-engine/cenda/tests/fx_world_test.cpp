// FX systems at play (mfx_world, no GL): timelines, parameters, lights, events, instances, systems changed while they run; and the
// graphs of effects. First written for the Java that bound it (OpenMason #98, #99, #104).

#include "particle_stage.hpp"

#include <set>

using namespace stage;

namespace {

omfx::System system_of(std::vector<omfx::Emitter> emitters) {
    omfx::System fx;
    fx.name = "fx";
    fx.emitters = std::move(emitters);
    return fx;
}
omfx::Effect streams(const char* name, float rate, float life = 100.F) {
    return with(still(name, life), [&](auto& x) { x.rate = rate; });
}
omfx::Parameter number_of(const char* name, float value) { return {name, omfx::ParameterType::scalar, {value, 0.F, 0.F, 0.F}}; }

// By name, as hosts set them.
void set(const Show& show, Instance& i, const char* name, std::array<float, 4> value) {
    i.parameters[static_cast<size_t>(show.world.fx(i.fx)->parameter_of(name))] = value;
    i.dirty = true;
}
float value_of(const Show& show, const Instance& i, const char* name) { return i.parameters[static_cast<size_t>(show.world.fx(i.fx)->parameter_of(name))][0]; }

// An effect alone in a system is the plain effect, bit for bit.
void a_system_of_one_is_the_effect() {
    for (const omfx::Effect& e : effect_presets()) {
        Stage plain(20'000, 77);
        Show show(20'000);
        show.stage.system.set_seed(77);
        const Point viewer{3, 2, 5}, at{0.25, 1.5, -0.5};
        for (Stage* s : {&plain, &show.stage}) {
            s->solid(ground);
            s->system.set_wind({0.7F, 0.F, -0.3F});
            s->system.set_viewer(&viewer);
            s->id(e);
        }
        if (e.rate > 0.F) plain.emitter(e, at); else plain.burst(e, at, 60);
        const Instance& i = show.play(omfx::single(e, 60), {e}, at);
        plain.steps(150);
        for (int f = 0; f < 150; f++) show.frame();
        const auto live = static_cast<size_t>(plain.live());
        CHECK(plain.system.spawned > 0 && plain.system.spawned == show.stage.system.spawned && plain.live() == show.stage.live() && i.live == plain.live());
        bool same = true;
        for (size_t c = 0; c < plain.system.columns.size(); c++) {
            same = same && std::equal(plain.system.columns[c].begin(), plain.system.columns[c].begin() + static_cast<std::ptrdiff_t>(live), show.stage.system.columns[c].begin());
        }
        CHECK(same && std::equal(plain.system.tint.begin(), plain.system.tint.begin() + static_cast<std::ptrdiff_t>(live), show.stage.system.tint.begin()));
    }
}

// ---- timelines -----------------------------------------------------------------------------------

void emitters_keep_their_times() {
    const omfx::Effect dot = still("dot", 100.F), stream = streams("stream", 60.F);
    omfx::System fx = system_of({bursts("first", dot, 5), bursts("later", dot, 3), bursts("ticks", dot, 1), plays("half", stream)});
    fx.emitters[1].delay = 0.5F;
    fx.emitters[2].loops = 3;
    fx.emitters[2].interval = 0.25F;
    fx.emitters[3].duration = 0.5F;
    fx.emitters[3].delay = 0.2F;
    for (const char* e : {"first", "later", "ticks", "half"}) fx.cues.push_back({omfx::CueTrigger::emitter_start, e, e, 1.F});
    fx.cues.push_back({omfx::CueTrigger::stop, {}, "done", 1.F});
    Show show(10'000);
    const Instance& i = show.play(fx, {dot, stream});
    show.run(1.5);
    CHECK((show.told == std::vector<std::string>{"sound first", "sound ticks", "sound half", "sound ticks", "sound later", "sound ticks", "sound done"}));
    const double due[] = {0, 0, 0.2, 0.25, 0.5, 0.5};
    for (size_t k = 0; k < std::size(due) && k < show.told_at.size(); k++) CHECK(near_to(show.told_at[k], due[k], 1.0 / 60 + 1e-6));
    CHECK(near_to(i.live, 5 + 3 + 3 + 30, 1) && i.alive());

    omfx::System pulse = system_of({bursts("pulse", still("p", 0.1F), 2)});
    pulse.emitters[0].loops = 0;
    pulse.emitters[0].interval = 0.5F;
    Show endless(1000);
    Instance& p = endless.play(pulse, {still("p", 0.1F)});
    endless.run(2.02);
    CHECK(endless.stage.system.spawned == 10);
    World::stop(p, 0.F);
    endless.run(0.5);
    CHECK(endless.stage.system.spawned == 10 && !p.alive());
}

void a_stop_fades_and_is_told_once() {
    omfx::System fx = system_of({plays("s", streams("s", 600.F, 0.5F))});
    fx.cues = {{omfx::CueTrigger::stop, {}, "end", 1.F}};
    Show show(10'000);
    Instance& i = show.play(fx, {streams("s", 600.F, 0.5F)});
    show.run(1);
    const int64_t full = show.stage.system.spawned;
    World::stop(i, 1.F);
    show.run(0.5);
    const int64_t half = show.stage.system.spawned;
    show.run(0.5);
    CHECK(near_to(static_cast<double>(half - full), 600 * 0.5 * 0.75, 10) && near_to(static_cast<double>(show.stage.system.spawned - half), 600 * 0.5 * 0.25, 10));
    CHECK(i.alive());
    show.run(0.6);
    CHECK(!i.alive() && show.count("sound end") == 1 && show.world.instance_count() == 1);
    i.retained = false;
    show.frame();
    CHECK(show.world.instance_count() == 0);
}

// ---- parameters and lights -----------------------------------------------------------------------

void parameters_drive_what_they_are_bound_to() {
    using omfx::Target;
    const omfx::Effect stream = launched(streams("stream", 100.F), 2.F, {0.F, 1.F, 0.F});
    omfx::System fx = system_of({plays("main", with(stream, [](auto& x) { x.start_size = x.end_size = {1.F, 1.F}; }))});
    fx.parameters = {number_of("intensity", 1.F), number_of("scale", 1.F), {"tint", omfx::ParameterType::color, {1.F, 1.F, 1.F, 1.F}},
                     {"aim", omfx::ParameterType::vector, {0.F, 1.F, 0.F, 0.F}}, {"shift", omfx::ParameterType::vector, {}}};
    fx.bindings = {{"intensity", Target::rate, {}, 1.F, 0.F}, {"scale", Target::size, {}, 1.F, 0.F}, {"scale", Target::speed, {}, 0.5F, 0.5F},
                   {"tint", Target::tint, {}, 1.F, 0.F}, {"aim", Target::direction, {}, 1.F, 0.F}, {"shift", Target::offset, "main", 2.F, 0.F}};
    Show show(10'000);
    Instance& i = show.play(fx, {with(stream, [](auto& x) { x.start_size = x.end_size = {1.F, 1.F}; })}, {10, 0, 0});
    set(show, i, "intensity", {0.5F});
    set(show, i, "scale", {3.F});
    set(show, i, "tint", {1.F, 128.F / 255.F, 0.F, 128.F / 255.F});
    set(show, i, "aim", {1.F, 0.F, 0.F});
    set(show, i, "shift", {0.F, 0.F, 1.F});
    show.run(1);
    CHECK(near_to(i.live, 50, 1));
    const Stage& s = show.stage;
    for (int32_t k = 0; k < s.live(); k++) {
        const double speed = std::hypot(s.value(kVx, k), s.value(kVy, k), s.value(kVz, k));
        CHECK(near_to(s.value(kSize0, k), 3, 1e-6) && s.tint(k) == 0xFF800080U && near_to(speed, 4, 1e-4) && s.value(kVx, k) > 0.99 * speed && near_to(s.z(k), 2, 1e-4));
    }
    set(show, i, "intensity", {0.F});
    const int32_t before = s.live();
    show.run(0.5);
    CHECK(s.live() == before);
}

void lights_follow_curves_parameters_and_stops() {
    using omfx::Target;
    omfx::System fx = system_of({plays("glow", streams("g", 1.F))});
    fx.parameters = {number_of("bright", 1.F), {"hue", omfx::ParameterType::color, {1.F, 1.F, 1.F, 1.F}}};
    fx.bindings = {{"bright", Target::light_intensity, {}, 1.F, 0.F}, {"hue", Target::light_color, {}, 1.F, 0.F}};
    fx.light = omfx::Light{0xFF8000FFU, 2.F, 10.F, {{0.F, 0.F}, {1.F, 1.F}}, false, 0.F, 0.F, {0.F, 1.F, 0.F}};
    Show show(100);
    Instance& i = show.play(fx, {streams("g", 1.F)}, {5, 0, 0});
    set(show, i, "bright", {1.5F});
    set(show, i, "hue", {128.F / 255.F, 1.F, 1.F, 1.F});
    show.run(0.5);
    std::vector<mfx_light> l = show.lights();
    CHECK(l.size() == 1);
    if (l.size() != 1) return;
    CHECK(l[0].x == 5 && l[0].y == 1 && l[0].radius == 10.F && near_to(l[0].intensity, 2 * 1.5 * 0.5, 0.06));
    CHECK(near_to(l[0].r, 128 / 255.0, 1e-3) && near_to(l[0].g, 128 / 255.0, 1e-3) && near_to(l[0].b, 0, 1e-6));
    World::stop(i, 1.F);
    show.run(0.5);
    l = show.lights();
    CHECK(l.size() == 1 && near_to(l[0].intensity, 2 * 1.5 * 0.5, 0.06));
    show.run(0.6);
    CHECK(show.lights().empty());

    omfx::System torch = system_of({plays("e", streams("f", 1.F))});
    torch.light = omfx::Light{kWhite, 1.F, 4.F, {}, false, 0.4F, 8.F, {}};
    Show two(100);
    const int32_t id = two.compile(torch, {streams("f", 1.F)});
    two.play(id);
    two.play(id);
    float low = 9.F, high = 0.F;
    bool differ = false;
    for (int f = 0; f < 120; f++) {
        two.frame();
        const auto both = two.lights();
        CHECK(both.size() == 2);
        for (const mfx_light& x : both) low = std::min(low, x.intensity), high = std::max(high, x.intensity);
        differ = differ || both[0].intensity != both[1].intensity;
    }
    CHECK(low >= 0.6F - 1e-6F && high <= 1.F && high - low > 0.1F && differ);
}

// ---- events --------------------------------------------------------------------------------------

void deaths_hits_and_raised_events_go_where_they_should() {
    const omfx::Effect brief = still("short", 0.2F), child = still("child", 100.F);
    omfx::System fx = system_of({bursts("a", brief, 10), waits("b", child)});
    fx.emitters[1].tint = 0x00FF00FFU;
    fx.handlers = {{omfx::EventTrigger::death, "a", "b", 2, 0.F, 1.F, "pop", "pop"}};
    Show chain(1000);
    const Instance& i = chain.play(fx, {brief, child}, {1, 2, 3});
    chain.run(0.4);
    CHECK(chain.count("event pop") == 10 && chain.count("sound pop") == 10 && chain.stage.live() == 20 && i.live == 20);
    for (const mfx_output& o : chain.outputs) CHECK(near_to(o.x, 1, 1e-5) && near_to(o.y, 2, 1e-5) && near_to(o.z, 3, 1e-5));
    for (int32_t k = 0; k < chain.stage.live(); k++) CHECK(chain.stage.name(k) == "child" && chain.stage.tint(k) == 0x00FF00FFU);

    const omfx::Effect drop = colliding(launched(with(still("drop", 3.F), [](auto& x) { x.start_size = x.end_size = {1.F, 1.F}; }), 4.F, {0.F, -1.F, 0.F}), 0.F, 0.F);
    const omfx::Effect puff = still("puff", 100.F);
    omfx::System hits = system_of({bursts("drops", drop, 6), waits("puff", puff)});
    hits.emitters[1].offset = {0.F, 5.F, 0.F};
    hits.handlers = {{omfx::EventTrigger::collision, "drops", {}, 0, 0.F, 1.F, "hit", {}}, {omfx::EventTrigger::custom, "boom", "puff", 4, 0.F, 1.F, "boom", {}}};
    Show impacts(1000);
    impacts.stage.solid(ground);
    Instance& h = impacts.play(hits, {drop, puff}, {0, 2, 0});
    impacts.run(1);
    CHECK(impacts.count("event hit") == 6);  // each once: then it rests
    for (const mfx_output& o : impacts.outputs) CHECK(near_to(o.y, 0.5, 0.1));
    impacts.world.raise(h, 1);
    impacts.frame();
    CHECK(impacts.count("event boom") == 1 && impacts.stage.live("puff") == 4);
    for (int32_t k = 0; k < impacts.stage.live(); k++) CHECK(impacts.stage.name(k) != "puff" || near_to(impacts.stage.y(k), 7, 1e-5));

    omfx::System thin = system_of({bursts("a", still("x", 0.05F), 1000)});
    thin.handlers = {{omfx::EventTrigger::death, "a", {}, 0, 0.F, 0.25F, "e", {}}};
    Show chance(2000);
    chance.play(thin, {still("x", 0.05F)});
    chance.run(0.2);
    CHECK(near_to(static_cast<double>(chance.count("event e")), 250, 50));
}

void presets_play_out() {
    const auto& all = system_presets();
    const auto named = [&](const char* name) -> const omfx::Document& { return *std::find_if(all.begin(), all.end(), [&](const auto& d) { return d.system.name == name; }); };
    // What a rocket sheds keeps its instance alive and sets nothing off.
    Show rocket(20'000);
    const Instance& r = rocket.play(named("firework"));
    rocket.run(1);
    CHECK(rocket.count("event boom") == 0 && r.live > 1);
    rocket.run(0.3);
    CHECK(rocket.count("event boom") == 1 && rocket.count("sound firework-boom") == 1);
    rocket.run(3);
    CHECK(!r.alive() && r.live == 0);

    Show blast(20'000);
    blast.stage.solid(ground);
    Instance& b = blast.play(named("explosion"), {0, 1, 0});
    set(blast, b, "debrisTint", {0.5F, 0.5F, 0.5F, 1.F});
    blast.frame();
    const auto flash = blast.lights();
    CHECK(flash.size() == 1 && flash[0].intensity > 5.F);
    blast.run(0.8);
    CHECK(blast.lights().empty() && blast.count("sound explosion") == 1 && blast.count("event debris-land") > 0 && blast.count("event debris-land") < 40);
    CHECK(blast.stage.live("dust") > 0);
    bool grey = false;
    for (int32_t k = 0; k < blast.stage.live(); k++) grey = grey || (blast.stage.name(k) == "debris" && blast.stage.tint(k) >> 24U <= 0x80U);
    CHECK(grey);
    blast.run(5);
    CHECK(!b.alive());

    Show fire(20'000);
    Instance& f = fire.play(named("campfire"));
    fire.run(0.5);
    CHECK(fire.stage.live("smoke") == 0);
    fire.run(1);
    CHECK(fire.stage.live("smoke") > 0);
    fire.run(5);
    CHECK(f.alive());
    World::stop(f, 0.5F);
    fire.run(6);
    CHECK(!f.alive());
}

// ---- instances -----------------------------------------------------------------------------------

void slots_come_back() {
    Show show(1000, 8);
    const omfx::Effect b = still("b", 0.1F);
    const int32_t fx = show.compile(system_of({bursts("b", b, 3)}), {b});
    for (int wave = 0; wave < 20; wave++) {
        for (int k = 0; k < 8; k++) show.play(fx).retained = false;
        CHECK(show.world.play(fx, {}) == -1);
        show.run(0.2);
        CHECK(show.world.instance_count() == 0);
    }
    CHECK(show.stage.system.spawned == 20 * 8 * 3 && show.world.plays_refused == 20 && show.world.pooled() == 8);

    Show cleared(1000);
    const Instance& i = cleared.play(omfx::single(still("x", 100.F), 50), {still("x", 100.F)});
    cleared.frame();
    CHECK(i.live == 50);
    cleared.stage.system.clear_particles();
    CHECK(i.live == 0 && !i.alive());

    Show moved(1000);
    Instance& m = moved.play(omfx::single(streams("m", 60.F), 0), {streams("m", 60.F)});
    moved.run(0.5);
    const int32_t there = moved.stage.live();
    m.at = {10, 0, 0};
    moved.run(0.5);
    int stayed = 0, came = 0;
    for (int32_t k = 0; k < moved.stage.live(); k++) stayed += moved.stage.x(k) == 0 ? 1 : 0, came += moved.stage.x(k) == 10 ? 1 : 0;
    CHECK(stayed == there && came == moved.stage.live() - there);
}

// ---- a system changed while it runs --------------------------------------------------------------

void a_changed_system_goes_on() {
    const omfx::Effect steady = streams("steady", 30.F);
    omfx::System one = system_of({plays("a", steady)}), two = one;
    one.parameters = {number_of("intensity", 1.F), number_of("gone", 1.F)};
    two.parameters = {number_of("fresh", 3.F), number_of("intensity", 1.F)};
    two.emitters[0].rate_scale = 2.F;
    Show show(10'000);
    Instance& i = show.play(one, {steady});
    set(show, i, "intensity", {0.25F});
    show.run(1);
    const int32_t before = show.stage.live();
    const double time = i.time;
    CHECK(before > 20 && !show.world.retarget(i, i.fx));
    CHECK(show.world.retarget(i, show.compile(two, {})) && i.time == time && show.stage.live() == before && i.live == before);
    CHECK(value_of(show, i, "intensity") == 0.25F && value_of(show, i, "fresh") == 3.F);
    show.run(1);
    CHECK(show.stage.live() - before > 50 && show.stage.live() - before < 70);  // at the new rate, not from the start

    const omfx::Effect dot = still("dot", 100.F);
    omfx::System first = system_of({bursts("a", dot, 1)}), more = first;
    more.emitters.push_back(bursts("b", dot, 10));
    more.emitters[1].interval = 0.5F;
    more.emitters[1].loops = 0;
    Show late(10'000);
    Instance& l = late.play(first, {dot});
    late.run(5);
    CHECK(late.stage.live() == 1);
    late.world.retarget(l, late.compile(more, {}));
    late.frame();
    CHECK(late.stage.live() == 11);  // the cycle that is due, not the ten it missed
    late.run(0.5);
    CHECK(late.stage.live() == 21);
}

void routes_follow_their_emitters() {
    const omfx::Effect brief = still("brief", 0.5F), child = still("child", 100.F), pad = still("pad", 100.F);
    omfx::System one = system_of({waits("x", pad), bursts("a", brief, 5), waits("b", child)}), two = system_of({bursts("a", brief, 5), waits("b", child)});
    one.handlers = two.handlers = {{omfx::EventTrigger::death, "a", "b", 1, 0.F, 1.F, {}, {}}};
    Show show(1000);
    Instance& i = show.play(one, {pad, brief, child});
    show.frame();
    CHECK(show.stage.live() == 5);
    const int32_t without_x = show.compile(two, {});
    show.world.retarget(i, without_x);  // "a" is another number now
    show.run(1);
    CHECK(show.stage.live() == 5 && show.stage.live("child") == 5);
    Instance& other = show.play(without_x);
    show.frame();
    const int32_t alive = show.stage.live();
    show.world.retarget(other, show.compile(system_of({waits("b", child)}), {}));
    show.run(1);
    CHECK(show.stage.live() == alive - 5 && i.live + other.live == show.stage.live());  // nobody's children, but still counted
}

// ---- graphs --------------------------------------------------------------------------------------

omfx::Effect drifting(const char* name, omfx::Graph graph) {
    omfx::Effect e = launched(still(name, 5.F), 0.5F, {0.F, 1.F, 0.F});
    e.graph = std::move(graph);
    return e;
}
omfx::Graph graph_of(std::vector<omfx::StageStack> stages, std::vector<omfx::Attribute> attributes = {}) { return {omfx::kGraphVersion, std::move(attributes), std::move(stages)}; }

void graphs_change_what_particles_do() {
    using omfx::Stage;
    stage::Stage s(1000, 5);
    s.burst(launched(still("plain", 5.F), 0.5F, {0.F, 1.F, 0.F}), {}, 1);
    s.burst(drifting("swirl", graph_of({stack_with(Stage::particle_update, curl_noise(6.F, 0.7F, 0.3F), "forces")})), {0.3, 0.2, 0.1}, 200);
    s.steps(120);
    double aside = 0;
    for (int32_t i = 0; i < s.live(); i++) {
        if (s.name(i) == "plain") CHECK(near_to(s.x(i), 0, 1e-6)); else aside = std::max(aside, std::hypot(s.x(i) - 0.3, s.z(i) - 0.1));
    }
    CHECK(aside > 0.3);

    // An attribute of its own: random at birth, cooling, and what is never read takes no room.
    const omfx::Graph hot = graph_of({{Stage::particle_spawn, {builtin("initialize"), module("init", {node("r", Op::random), number("half", {0.5F}), node("hr", Op::mul, {"r", "half"}), node("h", Op::add, {"hr", "half"}),
                                                                                                      writes("w", "heat", "h"), number("d", {7.F}), writes("w2", "debug", "d")})}},
                                      stack_with(Stage::particle_update, module("cool", {reads("h", "heat"), node("dt", Op::dt), number("rate", {0.5F}), node("drop", Op::mul, {"rate", "dt"}), node("h2", Op::sub, {"h", "drop"}),
                                                                                         number("zero", {0.F}), node("h3", Op::max, {"h2", "zero"}), writes("w", "heat", "h3"), writes("size", "startSize", "h3")}))},
                                     {{"heat", omfx::ValueType::scalar, {0.F}}, {"debug", omfx::ValueType::scalar, {0.F}}});
    stage::Stage h(1000, 9);
    h.burst(drifting("hot", hot), {}, 100);
    CHECK(h.system.custom_names == std::vector<std::string>{"heat"});
    const std::vector<float>& heat = h.system.custom.at(0);
    const auto [low, high] = std::minmax_element(heat.begin(), heat.begin() + 100);
    CHECK(*low >= 0.5F && *high < 1.F && *high - *low > 0.3F);
    const float first = heat[0];
    h.steps(60);
    CHECK(near_to(h.system.custom[0][0], static_cast<double>(first) - 0.5, 1e-4) && static_cast<double>(h.system.custom[0][0]) == h.value(kSize0, 0));

    stage::Stage p(10'000);
    p.emitter(with(drifting("pulse", graph_of({stack_with(Stage::emitter_update, pulsing_rate(1.F))})), [](auto& x) { x.rate = 400.F, x.lifetime = {10.F, 10.F}; }));
    int64_t last = 0, quarter[4];
    for (int64_t& q : quarter) {
        p.steps(15);
        q = p.system.spawned - last;
        last = p.system.spawned;
    }
    CHECK(quarter[0] > 60 && quarter[1] > 60 && quarter[2] < 40 && quarter[3] < 40 && near_to(static_cast<double>(last), 200, 3));
}

void programs_are_as_short_as_they_can_be() {
    using omfx::Stage;
    const Program smoke = compile(preset("smoke")).update;
    const std::string all = disassemble(smoke), lanes = all.substr(all.find("; lanes"));
    CHECK(lanes.find("exp") == std::string::npos && lanes.find("wind") == std::string::npos && all.find("exp") < all.find("; lanes"));
    size_t broadcasts = 0;
    for (size_t at = lanes.find("bcast"); at != std::string::npos; at = lanes.find("bcast", at + 1)) broadcasts++;
    CHECK(broadcasts == 5 && instruction_count(smoke.lane_code) == 34 && smoke.lane_registers <= 20);
    const auto folded = drifting("fold", graph_of({stack_with(Stage::particle_update, module("folded", {number("a", {2.F}), number("b", {3.F}), node("ab", Op::mul, {"a", "b"}), node("s", Op::sin, {"ab"}),
                                                                                                        reads("r", "rotation"), node("r2", Op::add, {"r", "s"}), writes("w", "rotation", "r2")}))}));
    CHECK(disassemble(compile(folded).update).find("sin") == std::string::npos);
    omfx::Effect spelled = preset("rain");  // a stage that is left out runs its default
    spelled.graph = graph_of({});
    for (const Stage st : {Stage::particle_spawn, Stage::particle_update, Stage::emitter_update}) spelled.graph->stages.push_back({st, omfx::default_stack(st)});
    CHECK(compile(spelled).update == compile(preset("rain")).update);
}

void graphs_are_checked_and_survive_json() {
    using omfx::Stage;
    const auto rejected = [](std::vector<omfx::Node> nodes) {
        return refused([&] {
            const omfx::Effect e = drifting("x", graph_of({stack_with(Stage::particle_update, module("m", std::move(nodes)))}));
            omfx::validate(e);
            compile(e);
        });
    };
    CHECK(rejected({reads("x", "temperature"), writes("w", "rotation", "x")}).find("unknown attribute") != std::string::npos);
    CHECK(rejected({reads("p", "position"), writes("w", "rotation", "p")}).find("writes a VEC3") != std::string::npos);
    CHECK(rejected({number("c", {1.F}), writes("w", "normalizedAge", "c")}).find("read-only") != std::string::npos);
    CHECK(rejected({reads("p", "position"), number("c", {1.F, 2.F, 3.F}), node("d", Op::dot, {"p", "c"}), node("bad", Op::cross, {"d", "c"}), writes("w", "velocity", "bad")}).find("cross takes") != std::string::npos);
    CHECK(!rejected({node("a", Op::add, {"x", "y"})}).empty() && !rejected({node("t", Op::trail)}).empty());
    const auto stages_rejected = [](omfx::StageStack st) { return !refused([&] { compile(drifting("x", graph_of({st}))); }).empty(); };
    CHECK(stages_rejected({Stage::particle_update, {builtin("forces")}}) && stages_rejected({Stage::event, {module("e", {node("d", Op::dt)})}}));

    const omfx::Graph g = graph_of({{Stage::particle_spawn, {builtin("initialize"), module("seed", {node("r", Op::random), writes("w", "heat", "r")})}},
                                    {Stage::particle_update, {builtin("lifetime"), curl_noise(2.F, 0.5F, 0.1F), builtin("forces"), attractor(0.F, 2.F, 0.F, 3.F), builtin("move"),
                                                              module("curve", {reads("t", "normalizedAge"), node("c", Op::curve, {"t"}, {0.F, 1.F, 0.5F, 2.F, 1.F, 0.F}), reads("h", "heat"), node("m", Op::mul, {"c", "h"}), writes("w", "startSize", "m")})}},
                                    stack_with(Stage::emitter_update, pulsing_rate(2.F))},
                                   {{"swirl", omfx::ValueType::vec3, {0.F, 1.F, 0.F}}, {"heat", omfx::ValueType::scalar, {0.5F}}});
    const std::string json = omfx::write_graph(g);
    CHECK(omfx::read_graph(json) == g && omfx::write_graph(omfx::read_graph(json)) == json);
    const Programs a = compile(colliding(drifting("a", g), 0.3F, 0.5F)), b = compile(colliding(drifting("a", omfx::read_graph(json)), 0.3F, 0.5F));
    CHECK(a.update == b.update && a.spawn == b.spawn && a.emitter == b.emitter && a.custom_names == std::vector<std::string>{"heat"});
    CHECK(!refused([] { omfx::read_graph(R"({"format":"openmason.fxgraph","version":2})"); }).empty());
    CHECK(!refused([] { omfx::read_graph(R"({"stages":[{"stage":"particle_update","modules":[{"name":"m","nodes":[{"id":"a","op":"teleport"}]}]}]})"); }).empty());
}

}  // namespace

int main() {
    a_system_of_one_is_the_effect();
    emitters_keep_their_times();
    a_stop_fades_and_is_told_once();
    parameters_drive_what_they_are_bound_to();
    lights_follow_curves_parameters_and_stops();
    deaths_hits_and_raised_events_go_where_they_should();
    presets_play_out();
    slots_come_back();
    a_changed_system_goes_on();
    routes_follow_their_emitters();
    graphs_change_what_particles_do();
    programs_are_as_short_as_they_can_be();
    graphs_are_checked_and_survive_json();
    return finish("fx_world");
}
