// What particles do (mfx_system, no GL): the budget, lifetimes, motion, emitters, shapes, collision, sub-emitters, effects replaced
// while they fly, and GPU effects where no GPU takes them. First written for the Java that bound it (OpenMason #97 - #100).

#include "particle_stage.hpp"

#include <set>

using namespace stage;

namespace {

const omfx::Effect kStill = still("e");

void the_budget_is_hard() {
    Stage s(100);
    const omfx::Effect e = with(kStill, [](auto& x) { x.priority = omfx::Priority::critical; });
    CHECK(s.burst(e, {}, 60) == 60 && s.burst(e, {}, 60) == 40 && s.burst(e, {}, 5) == 0);
    CHECK(s.live() == 100 && s.system.spawned == 100 && s.system.dropped == 25 && s.system.slots() == 100);
}

void storage_follows_the_load() {
    Stage s(100'000);
    CHECK(s.system.slots() == kInitialSlots);
    const int64_t idle = s.system.memory_bytes();
    s.burst(kStill, {}, 1000);
    CHECK(s.system.slots() >= 1000 && s.system.slots() < 4096 && s.system.memory_bytes() > idle);
    for (int32_t i = 0; i < s.live(); i++) CHECK(s.x(i) == 0);
    s.burst(kStill, {}, 200'000);
    CHECK(s.live() == 90'000 && s.system.slots() <= s.system.capacity());  // a normal effect fills nine tenths at most
}

void priorities_keep_room_for_what_matters_more() {
    Stage s(100);
    const omfx::Effect weather = with(still("weather"), [](auto& x) { x.priority = omfx::Priority::ambient; });
    const omfx::Effect hit = with(still("hit"), [](auto& x) { x.priority = omfx::Priority::critical; });
    CHECK(s.burst(weather, {}, 500) == 60 && s.burst(still("dust"), {}, 500) == 30 && s.burst(hit, {}, 500) == 10 && s.burst(weather, {}, 1) == 0);
    CHECK(s.system.dropped == 440 + 470 + 490 + 1);
}

void an_effect_can_have_a_cap_of_its_own() {
    Stage s(1000);
    const omfx::Effect capped = with(still("capped", 0.5F), [](auto& x) { x.max_live = 25; });
    CHECK(s.burst(capped, {}, 100) == 25 && s.live("capped") == 25 && s.burst(kStill, {}, 10) == 10);
    s.steps(4, 0.2F);
    CHECK(s.live("capped") == 0 && s.burst(capped, {}, 100) == 25);
}

void far_ones_thin_out() {
    Stage s(100'000);
    const omfx::Effect far_one = with(still("far"), [](auto& x) { x.lod_distance = 10.F; });
    CHECK(s.burst(far_one, {50, 0, 0}, 1000) == 1000);  // nobody looks
    const Point viewer{};
    s.system.clear_particles();
    s.system.set_viewer(&viewer);
    CHECK(s.burst(far_one, {8, 0, 0}, 1000) == 1000 && near_to(s.burst(far_one, {15, 0, 0}, 1000), 500, 60));
    CHECK(s.burst(far_one, {25, 0, 0}, 1000) == 0 && near_to(static_cast<double>(s.system.lod_skipped), 1500, 60));
    CHECK(s.burst(kStill, {25, 0, 0}, 1000) == 1000);
}

void the_dead_leave_the_others_alone() {
    Stage s(16);
    for (int i = 0; i < 6; i++) s.burst(i % 2 == 0 ? still("short", 0.5F) : still("long", 5.F), {static_cast<double>(i), 0, 0}, 1);
    s.steps(3, 0.2F);
    std::set<double> left;
    for (int32_t i = 0; i < s.live(); i++) {
        CHECK(s.name(i) == "long");
        left.insert(s.x(i));
    }
    CHECK((left == std::set<double>{1, 3, 5}));
}

void they_fall_and_slow_down_as_they_should() {
    Stage s(4);
    s.burst(with(kStill, [](auto& x) { x.gravity = {0.F, -10.F, 0.F}; }), {0, 100, 0}, 1);
    const float dt = 1.F / 240.F;
    s.steps(240, dt);
    const auto step = static_cast<double>(dt);
    CHECK(near_to(s.y(0), 100 - 10 * step * step * 240 * 241 / 2, 1e-3) && near_to(s.value(kVy, 0), -10, 1e-3));
    Stage d(4);
    d.burst(with(launched(kStill, 4.F, {1.F, 0.F, 0.F}), [](auto& x) { x.drag = 2.F; }), {}, 1);
    d.steps(60);
    CHECK(near_to(d.value(kVx, 0), 4 * std::exp(-2.0), 1e-4));
}

void a_hitch_is_one_step_of_the_longest() {
    Stage s(4);
    s.burst(launched(kStill, 1.F, {1.F, 0.F, 0.F}), {}, 1);
    s.system.update(5.F);
    CHECK(near_to(s.x(0), static_cast<double>(kMaxStep), 1e-6));
    for (const float none : {0.F, -1.F, std::nanf("")}) s.system.update(none);
    CHECK(near_to(s.x(0), static_cast<double>(kMaxStep), 1e-6));
}

void rates_are_exact_over_time() {
    const omfx::Effect e = with(kStill, [](auto& x) { x.rate = 7.5F; });
    Stage s(10'000), doubled(10'000);
    s.emitter(e);
    s.steps(600);
    doubled.emitter(e).rate_scale = 2.F;
    doubled.steps(60);
    CHECK(near_to(static_cast<double>(s.system.spawned), 75, 1) && near_to(static_cast<double>(doubled.system.spawned), 15, 1));
    // One coarse step spreads the births along the stream.
    Stage stream(1000);
    stream.emitter(with(launched(kStill, 10.F, {1.F, 0.F, 0.F}), [](auto& x) { x.rate = 400.F; }));
    stream.system.update(0.1F);
    double low = 1e9, high = -1e9;
    for (int32_t i = 0; i < stream.live(); i++) low = std::min(low, stream.x(i)), high = std::max(high, stream.x(i));
    CHECK(high - low > 0.6 && high <= 1.0 + 1e-4);
}

void emitters_stop_when_they_are_told_to() {
    Stage s(1000);
    const omfx::Effect e = with(kStill, [](auto& x) { x.rate = 100.F; });
    const int32_t keep = s.system.create_emitter(s.id(e), {}), drop = s.system.create_emitter(s.id(e), {});
    s.system.emitter(keep)->remaining = 0.5F;
    s.system.emitter(drop)->remaining = 0.25F;
    s.system.emitter(drop)->remove_when_stopped = true;
    s.steps(60);
    CHECK(s.system.emitter(keep) != nullptr && !s.system.emitter(keep)->active && s.system.emitter(drop) == nullptr);
    CHECK(s.system.emitter_count() == 1 && near_to(static_cast<double>(s.system.spawned), 75, 2));
}

void shapes_and_cones_hold_what_they_spawn() {
    Stage s(8000);
    const auto shaped = [](const char* name, omfx::Shape shape, float radius, std::array<float, 3> half) {
        return with(still(name), [&](auto& x) { x.shape = shape, x.radius = radius, x.half = half; });
    };
    s.burst(shaped("sphere", omfx::Shape::sphere, 2.F, {}), {10, 10, 10}, 1000);
    for (int32_t i = 0; i < 1000; i++) CHECK(std::hypot(s.x(i) - 10, s.y(i) - 10, s.z(i) - 10) <= 2 + 1e-4);
    s.system.clear_particles();
    s.burst(shaped("box", omfx::Shape::box, 0.F, {1.F, 2.F, 3.F}), {}, 1000);
    double most = 0;
    for (int32_t i = 0; i < 1000; i++) {
        CHECK(std::fabs(s.x(i)) <= 1.00001 && std::fabs(s.y(i)) <= 2.00001 && std::fabs(s.z(i)) <= 3.00001);
        most = std::max(most, std::fabs(s.z(i)));
    }
    CHECK(most > 2.5);
    s.system.clear_particles();
    s.burst(shaped("disc", omfx::Shape::disc, 1.5F, {}), {0, 5, 0}, 1000);
    for (int32_t i = 0; i < 1000; i++) CHECK(near_to(s.y(i), 5, 1e-6) && std::hypot(s.x(i), s.z(i)) <= 1.5 + 1e-4);

    s.system.clear_particles();
    const omfx::Effect cone = with(launched(still("cone"), 3.F, {1.F, 1.F, 0.F}), [](auto& x) { x.spread = 20.F; });
    s.burst(cone, {}, 1000);
    s.burst(cone, {}, {0.F, 0.F, -5.F}, 1000, kWhite);
    for (int32_t i = 0; i < 2000; i++) {
        const double vx = s.value(kVx, i), vy = s.value(kVy, i), vz = s.value(kVz, i), speed = std::hypot(vx, vy, vz);
        const double cosine = i < 1000 ? (vx + vy) / std::sqrt(2.0) / speed : -vz / speed;
        CHECK(near_to(speed, 3, 1e-4) && cosine >= std::cos(20 * 3.14159265 / 180) - 1e-4);
    }
    s.system.clear_particles();
    s.burst(with(launched(still("omni"), 1.F, {0.F, 1.F, 0.F}), [](auto& x) { x.spread = 180.F; }), {}, 4000);
    double sum[3] = {};
    int down = 0;
    for (int32_t i = 0; i < 4000; i++) {
        for (int32_t c = 0; c < 3; c++) sum[c] += s.value(kVx + c, i) / 4000;
        down += s.value(kVy, i) < -0.5 ? 1 : 0;
    }
    CHECK(near_to(sum[0], 0, 0.05) && near_to(sum[1], 0, 0.05) && near_to(sum[2], 0, 0.05) && near_to(down, 1000, 120));
}

void tints_multiply_and_jitter_only_darkens() {
    Stage s(500);
    s.burst(with(kStill, [](auto& x) { x.color_end = 0x80808080U, x.color_jitter = 0.5F; }), {}, {0.F, 1.F, 0.F}, 400, 0xFF000080U);
    for (int32_t i = 0; i < 400; i++) CHECK((s.tint(i) & 0x00FFFFFFU) == 0x80U && (s.tint(i) >> 24U) >= 127);
}

void the_same_seed_gives_the_same_particles_and_an_anchor_moves_none() {
    Stage a(500, 42), b(500, 42);
    for (Stage* s : {&a, &b}) {
        s->emitter(preset("magic"), {1, 2, 3});
        s->steps(90);
    }
    CHECK(a.live() == b.live() && a.live() > 0 && a.system.columns == b.system.columns && a.system.tint == b.system.tint);
    Stage far_away(10);
    far_away.burst(kStill, {1'000'000.25, 64.5, -2'000'000.75}, 1);
    far_away.system.set_anchor({1'000'000, 64, -2'000'000});
    CHECK(near_to(far_away.x(0), 1'000'000.25, 1e-6) && near_to(far_away.z(0), -2'000'000.75, 1e-6) && near_to(far_away.value(kPx, 0), 0.25, 1e-6));
}

// ---- collision -----------------------------------------------------------------------------------

void they_land_and_lie_still() {
    Stage s(200);
    s.solid(ground);
    const omfx::Effect debris = colliding(with(still("debris"), [](auto& x) { x.speed = {2.F, 4.F}, x.spread = 60.F, x.gravity = {0.F, -20.F, 0.F}; }), 0.3F, 0.5F);
    s.burst(debris, {0.5, 2, 0.5}, 100);
    s.burst(with(still("ghost"), [](auto& x) { x.gravity = {0.F, -20.F, 0.F}; }), {0.5, 2, 0.5}, 1);
    for (int f = 0; f < 180; f++) {
        s.system.update(kDt);
        for (int32_t i = 0; i < s.live(); i++) CHECK(s.name(i) == "ghost" || s.y(i) >= 0.12);
    }
    for (int32_t i = 0; i < s.live(); i++) {
        CHECK(s.name(i) == "ghost" ? s.y(i) < -10 : near_to(s.y(i), 0.125, 0.02) && s.value(kVy, i) == 0);  // a radius above the floor
    }
}

void half_blocks_walls_and_fast_ones() {
    const auto small_one = [](const char* name) { return with(still(name), [](auto& x) { x.start_size = x.end_size = {0.1F, 0.1F}; }); };
    Stage snow(10);
    snow.solid([](int32_t, int32_t y, int32_t) { return y < 0 ? 1.F : y == 0 ? 0.375F : 0.F; });
    snow.burst(colliding(with(small_one("flake"), [](auto& x) { x.gravity = {0.F, -10.F, 0.F}; }), 0.F, 0.F), {0.5, 2, 0.5}, 1);
    snow.steps(180);
    CHECK(near_to(snow.y(0), 0.375 + 0.05, 0.03));
    Stage thin(10);
    thin.solid([](int32_t x, int32_t, int32_t) { return x == 5 ? 1.F : 0.F; });
    thin.burst(colliding(launched(small_one("bullet"), 40.F, {1.F, 0.F, 0.F}), 0.F, 1.F), {0.5, 0.5, 0.5}, 1);
    thin.system.update(0.25F);  // ten blocks in one step
    CHECK(thin.x(0) < 5 && near_to(thin.value(kVx, 0), 0, 1e-6));
    Stage wall(10);
    wall.solid([](int32_t x, int32_t, int32_t) { return x >= 2 ? 1.F : 0.F; });
    wall.burst(colliding(launched(small_one("slide"), 2.F, {1.F, 0.F, 1.F}), 0.F, 1.F), {0.5, 0.5, 0.5}, 1);
    wall.steps(120);
    CHECK(wall.x(0) < 2 && wall.z(0) > 2);
}

// ---- sub-emitters --------------------------------------------------------------------------------

void children_come_where_and_when_they_should() {
    Stage s(100);
    s.add(still("child"));
    s.burst(with(launched(still("parent", 0.5F), 4.F, {1.F, 0.F, 0.F}), [](auto& x) { x.sub_emitters = {{"child", omfx::Trigger::death, 3, 0.F, 0.5F}}; }), {}, 1);
    s.steps(3, 0.2F);
    CHECK(s.live("parent") == 0 && s.live("child") == 3);
    for (int32_t i = 0; i < s.live(); i++) CHECK(near_to(s.x(i), 1.6, 1e-4) && near_to(s.value(kVx, i), 2, 1e-5));

    Stage t(10'000);
    t.add(still("spark", 0.2F));
    t.burst(with(launched(still("rocket"), 10.F, {0.F, 1.F, 0.F}),
                 [](auto& x) { x.sub_emitters = {{"spark", omfx::Trigger::birth, 2, 0.F, 0.F}, {"spark", omfx::Trigger::trail, 1, 120.F, 0.F}}; }), {}, 1);
    CHECK(t.live("spark") == 2);
    const int64_t before = t.system.spawned;
    t.steps(60);
    double highest = 0;
    for (int32_t i = 0; i < t.live(); i++) highest = t.name(i) == "spark" ? std::max(highest, t.y(i)) : highest;
    CHECK(near_to(static_cast<double>(t.system.spawned - before), 120, 12) && highest > 9);

    Stage drop(100);
    drop.solid(ground);
    drop.add(still("splash", 0.1F));
    drop.burst(colliding(with(still("drop"), [](auto& x) { x.gravity = {0.F, -20.F, 0.F}, x.sub_emitters = {{"splash", omfx::Trigger::collision, 1, 0.F, 0.F}}; }), 0.F, 0.F), {0.5, 3, 0.5}, 1);
    drop.steps(120);
    CHECK(drop.system.spawned == 2);  // one on landing, none while it lies there
}

void too_many_events_are_counted() {
    Stage s(kMaxCapacity);
    s.add(still("c"));
    s.burst(with(still("p", 0.1F), [](auto& x) { x.sub_emitters = {{"c", omfx::Trigger::death, 1, 0.F, 0.F}}; }), {}, static_cast<int32_t>(kEventCapacity) + 500);
    s.system.update(0.2F);
    CHECK(s.live("c") == static_cast<int32_t>(kEventCapacity) && s.system.events_dropped == 500);
}

void presets_do_what_they_are_called() {
    Stage rocket(20'000, 5);
    rocket.burst(preset("firework"), {}, 1);
    rocket.steps(80);
    CHECK(rocket.live("firework") == 0 && rocket.live("firework-burst") > 100 && rocket.live("firework-trail") > 0);
    Stage rain(20'000, 9);
    rain.solid(ground);
    rain.emitter(preset("rain"), {0, 8, 0});
    rain.steps(90);
    CHECK(rain.live("ripple") > 50 && rain.live("rain-splash") > 50);
    for (int32_t i = 0; i < rain.live(); i++) CHECK(rain.name(i) != "ripple" || near_to(rain.y(i), 0, 0.05));
    for (const char* name : {"snow", "debris", "sparks", "splash"}) {  // what falls lands before it dies
        Stage s(5000, 11);
        s.solid(ground);
        s.burst(preset(name), {0, std::string(name) == "snow" ? 6.0 : 0.5, 0}, 200);
        bool landed = false;
        for (int f = 0; f < 20 * 60 && !landed && s.live() > 0; f++) {
            s.system.update(kDt);
            for (int32_t i = 0; i < s.live(); i++) landed = landed || s.y(i) < 0.05;
        }
        CHECK(landed);
    }
}

// ---- replacing ----------------------------------------------------------------------------------

void a_replaced_effect_goes_on_as_the_new_one() {
    Stage s(1000);
    const omfx::Effect one = with(still("edit", 5.F), [](auto& x) { x.rate = 60.F; });
    const int32_t id = s.add(one), emitter = s.system.create_emitter(id, {});
    s.system.update(0.5F);
    const int32_t alive = s.live();
    CHECK(alive > 0);
    s.system.replace(id, with(one, [](auto& x) { x.gravity = {0.F, -10.F, 0.F}; }), {});
    CHECK(s.live("edit") == alive && s.system.emitter(emitter)->effect == id);
    s.system.update(0.25F);
    for (int32_t i = 0; i < s.live(); i++) CHECK(s.value(kAge, i) <= 0.25 || s.value(kVy, i) < 0);
    s.burst(with(still("parent", 0.1F), [](auto& x) { x.sub_emitters = {{"edit", omfx::Trigger::death, 1, 0.F, 0.F}}; }), {}, 1);
    const int32_t before = s.live("edit");
    s.system.update(0.2F);
    CHECK(s.live("edit") > before);
}

// ---- the GPU without one -------------------------------------------------------------------------

omfx::Effect on_gpu(float life) {
    return with(still("g", life), [](auto& x) { x.simulation = omfx::Simulation::gpu; });
}

void gpu_effects_run_where_they_can() {
    Stage cpu(1024);
    CHECK(cpu.burst(on_gpu(1.F), {}, 10) == 10 && cpu.live() == 10 && cpu.system.gpu() == nullptr);
    Stage late(1024);  // the GPU comes after the effects
    late.add(on_gpu(1.F));
    late.system.start_gpu();
    CHECK(late.burst(on_gpu(1.F), {}, 10) == 10 && late.burst(kStill, {}, 5) == 5 && late.live() == 5 && late.system.spawned == 15);
    Stage idle(1024);  // no renderer steps them
    idle.system.start_gpu();
    idle.burst(on_gpu(10.F), {}, 4);
    idle.steps(kGpuIdleLimit + 1);
    CHECK(idle.system.gpu() == nullptr && idle.live() == 4);
    Stage full(1024);
    full.system.start_gpu();
    for (int i = 0; i < 4096; i++) full.burst(on_gpu(1.F), {}, 1);
    CHECK(full.burst(on_gpu(1.F), {}, 1) == 0 && full.system.gpu()->requests_dropped == 1);
    full.system.clear_particles();
    CHECK(full.burst(on_gpu(1.F), {}, 1) == 1);
}

void instances_outlive_the_way_back_to_the_cpu() {
    Show show(1024);
    show.stage.system.start_gpu();
    show.stage.system.set_anchor({100, 0, 0});
    const Instance& i = show.play(omfx::single(on_gpu(2.F), 7), {on_gpu(2.F)}, {105, 2, -3});
    show.frame();
    CHECK(i.live == 7 && show.stage.live() == 0);
    show.stage.system.set_anchor({90, 0, 0});
    show.stage.system.fall_back_to_cpu();
    CHECK(show.stage.live() == 7 && near_to(show.stage.x(0), 105, 1e-4) && i.live == 7);  // where it was asked for, counted once

    Show timed(1024);
    timed.stage.system.start_gpu();
    const Instance& t = timed.play(omfx::single(on_gpu(0.5F), 12), {on_gpu(0.5F)});
    timed.frame();
    CHECK(t.live == 12 && t.alive() && timed.stage.system.gpu()->held() == 12);
    int frames = 1;
    for (; t.alive() && frames < 300; frames++) timed.frame();
    CHECK(!t.alive() && near_to(frames / 60.0, 0.5 + 0.25, 0.1) && timed.stage.system.gpu()->held() == 0);  // its life and the time a count takes to come back
}

}  // namespace

int main() {
    the_budget_is_hard();
    storage_follows_the_load();
    priorities_keep_room_for_what_matters_more();
    an_effect_can_have_a_cap_of_its_own();
    far_ones_thin_out();
    the_dead_leave_the_others_alone();
    they_fall_and_slow_down_as_they_should();
    a_hitch_is_one_step_of_the_longest();
    rates_are_exact_over_time();
    emitters_stop_when_they_are_told_to();
    shapes_and_cones_hold_what_they_spawn();
    tints_multiply_and_jitter_only_darkens();
    the_same_seed_gives_the_same_particles_and_an_anchor_moves_none();
    they_land_and_lie_still();
    half_blocks_walls_and_fast_ones();
    children_come_where_and_when_they_should();
    too_many_events_are_counted();
    presets_do_what_they_are_called();
    a_replaced_effect_goes_on_as_the_new_one();
    gpu_effects_run_where_they_can();
    instances_outlive_the_way_back_to_the_cpu();
    return finish("particles_sim");
}
