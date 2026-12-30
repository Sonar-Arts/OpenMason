// The particle runtime (mfx_*, OpenMason #200) without GL. That it gives the particles the Java one gave is
// editor_fx's, which replays recordings of it; here is what those do not show: the GPU queue, what the collider is asked, a graph
// Java compiled wrong, documents and handles that are not right.

#include "mason/particles.h"

#include "omformat/omfx_wire.hpp"
#include "particles/fx_world.hpp"
#include "particles/presets.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <new>
#include <string>
#include <vector>

namespace {

int failures = 0;

#define CHECK(cond)                                                                       \
    do {                                                                                  \
        if (!(cond)) {                                                                    \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                                   \
        }                                                                                 \
    } while (0)

using namespace mason::particles;
using omfx::Op;

constexpr float kDt = 1.F / 60.F;

omfx::Effect still(const char* name) {
    omfx::Effect e;
    e.name = name;
    e.lifetime = {100.F, 100.F};
    e.rate = 0.F;
    e.speed = {};
    e.spread = 0.F;
    e.fade_out = 0.F;
    return e;
}

omfx::Node node(const char* id, Op op, std::vector<std::string> in = {}, std::vector<float> values = {},
                std::optional<std::string> attribute = {}) {
    return {id, op, std::move(in), std::move(values), std::move(attribute)};
}

omfx::Graph update_with(omfx::Module module) {
    omfx::Graph g;
    std::vector<omfx::Module> stack = omfx::default_stack(omfx::Stage::particle_update);
    stack.insert(stack.begin() + 1, std::move(module));
    g.stages.push_back({omfx::Stage::particle_update, std::move(stack)});
    return g;
}

const uint8_t* at_of(const omfx::Bytes& b) { return reinterpret_cast<const uint8_t*>(b.data()); }
int64_t bytes_in(const omfx::Bytes& b) { return static_cast<int64_t>(b.size()); }

int32_t compile_in(mfx_system* s, const omfx::Effect& e, std::vector<int32_t> targets = {}) {
    const omfx::Bytes wire = omfx::encode(e);
    return mfx_system_compile(s, at_of(wire), bytes_in(wire), targets.data(), static_cast<int32_t>(targets.size()));
}

bool says(const char* part) {
    if (std::strstr(mfx_last_error(), part) != nullptr) return true;
    std::fprintf(stderr, "expected \"%s\" in \"%s\"\n", part, mfx_last_error());
    return false;
}

// ---- graphs --------------------------------------------------------------------------------------

// The Java compiler freed an input given twice (dot(v, v)) twice, and handed the register that still held the velocity
// to someone else.
void test_an_input_given_twice() {
    omfx::Effect e = still("twice");
    e.speed = {2.F, 2.F};
    e.graph = update_with({"m", {}, {node("v", Op::read, {}, {}, "velocity"), node("d", Op::dot, {"v", "v"}),
                                     node("a", Op::sqrt, {"d"}), node("b", Op::add, {"a", "a"}),
                                     node("w", Op::write, {"b"}, {}, "startSize")}});
    System s(16, 1);
    s.burst(s.compile(e, {}), {}, nullptr, 3, 0xFFFFFFFFU);
    s.update(kDt);
    for (size_t i = 0; i < 3; i++) {
        CHECK(std::fabs(s.columns[kVy][i] - 2.F) < 1e-6F);
        CHECK(std::fabs(s.columns[kSize0][i] - 4.F) < 1e-6F);
        CHECK(std::fabs(s.columns[kPy][i] - 2.F * kDt) < 1e-6F);
    }
}

void test_curl_noise_neither_gathers_nor_thins() {
    const float h = 1e-2F;
    double worst = 0, typical = 0;
    const auto at = [](float x, float y, float z) {
        Vec3 c;
        curl(x, y, z, c.x, c.y, c.z);
        return c;
    };
    for (int k = 0; k < 50; k++) {
        const auto f = static_cast<float>(k);
        const float x = f * 0.37F, y = f * 0.11F - 2.F, z = 1.3F - f * 0.23F;
        const double divergence = static_cast<double>(at(x + h, y, z).x - at(x - h, y, z).x + at(x, y + h, z).y
                                                      - at(x, y - h, z).y + at(x, y, z + h).z - at(x, y, z - h).z)
                                  / static_cast<double>(2 * h);
        const Vec3 c = at(x, y, z);
        worst = std::max(worst, std::fabs(divergence));
        typical += static_cast<double>(std::sqrt(c.x * c.x + c.y * c.y + c.z * c.z)) / 50;
    }
    CHECK(typical > 0.3 && worst < 0.05 * typical);
}

void test_numbers_like_javas() {
    const float nan = std::numeric_limits<float>::quiet_NaN();
    CHECK(to_int(1e20) == std::numeric_limits<int32_t>::max() && to_int(-1e20) == std::numeric_limits<int32_t>::min());
    CHECK(to_int(static_cast<double>(nan)) == 0 && to_int(-1.9) == -1);
    CHECK(floor_int(-1.5) == -2 && floor_int(-2.0) == -2 && floor_int(1.999) == 1 && floor_int(-0.0) == 0);
    CHECK(floor_int(5e9) == std::numeric_limits<int32_t>::max() && floor_int(-5e9) == std::numeric_limits<int32_t>::min());
    CHECK(round_int(2.5F) == 3 && round_int(-2.5F) == -2 && round_int(0.49999997F) == 0);
    CHECK(std::isnan(min_of(1.F, nan)) && std::isnan(max_of(nan, 1.F)));
    CHECK(std::signbit(min_of(0.F, -0.F)) && std::signbit(min_of(-0.F, 0.F)));
    CHECK(!std::signbit(max_of(0.F, -0.F)) && !std::signbit(max_of(-0.F, 0.F)));
}

// ---- the collider --------------------------------------------------------------------------------

struct Asked {
    int calls = 0, most = 0, cells = 0;
};

void floor_below_zero(void* user, const int32_t*, const int32_t* y, const int32_t*, int32_t count, float* heights) {
    auto& a = *static_cast<Asked*>(user);
    a.calls++;
    a.most = std::max(a.most, count);
    a.cells += count;
    for (int32_t i = 0; i < count; i++) heights[i] = y[i] < 0 ? 1.F : 0.F;
}

void test_the_collider_is_asked_in_batches() {
    omfx::Effect e = still("falls");
    e.lifetime = {100.F, 100.F};
    e.gravity = {0.F, -20.F, 0.F};
    e.collides = true;
    e.bounce = 0.F;
    e.friction = 0.5F;
    e.speed = {1.F, 1.F};
    e.direction = {1.F, 0.F, 0.F};
    System s(4000, 3);
    Asked asked;
    s.set_collider(floor_below_zero, &asked);
    s.burst(s.compile(e, {}), {0.5, 1.0, 0.5}, nullptr, 1000, 0xFFFFFFFFU);
    s.update(kDt);
    CHECK(asked.most == kChunk && asked.cells == 2000);  // two axes move
    CHECK(asked.calls == 8);                             // 4 chunks of them
    for (int i = 0; i < 2000; i++) s.update(kDt);
    for (size_t i = 0; i < 1000; i++) {
        CHECK(std::fabs(s.columns[kPy][i] - 0.125F) < 0.02F);  // lies on the floor, a radius above it
        // At rest a speed is 0 or a number like any other, never one of the tiny ones that cost a hundredfold.
        CHECK(s.columns[kVx][i] == 0.F || std::isnormal(s.columns[kVx][i]));
    }
}

// ---- the GPU queue ------------------------------------------------------------------------------

omfx::Effect on_gpu(const char* name, float life) {
    omfx::Effect e = still(name);
    e.lifetime = {life, life};
    e.simulation = omfx::Simulation::gpu;
    return e;
}

struct GpuScene {
    System system{1024, 1};
    World world{system, 16};
    int32_t slot;
    explicit GpuScene(const omfx::Effect& e, int32_t burst, std::vector<omfx::EventHandler> handlers = {}) {
        system.start_gpu();
        omfx::System fx = omfx::single(e, burst);
        fx.handlers = std::move(handlers);
        slot = world.play(world.compile(fx, {system.compile(e, {})}), {1, 2, 3});
        frame();
    }
    int events = 0;
    void frame() {
        for (int32_t p = MFX_PHASE_START; p <= MFX_PHASE_RETIRE; p++) {
            world.phase(p, kDt);
            for (const mfx_output& o : world.outputs) events += o.kind == MFX_EVENT ? 1 : 0;
        }
    }
    [[nodiscard]] const Instance& instance() { return *world.instance(slot); }
};

void test_requests_carry_what_a_spawn_is() {
    GpuScene g(on_gpu("g", 1.F), 10);
    const GpuQueue& q = *g.system.gpu();
    CHECK(q.requests.size() == 1 && q.requests[0].count == 10 && q.requests[0].owner == (1 << 8));
    CHECK(q.requests[0].x == 1 && q.requests[0].y == 2 && q.requests[0].z == 3 && q.requests[0].dy == 1.F);
    CHECK(g.system.live() == 0 && g.instance().live == 10 && q.held() == 10 && q.max_owner_slot() == 1);
    CHECK(q.pending_dt == kDt);
    g.system.clear_particles();
    CHECK(q.requests.empty() && q.clear_requested && q.held() == 0 && g.instance().live == 0);
}

void test_owners_are_done_when_the_gpu_counts_none() {
    GpuScene g(on_gpu("g", 30.F), 3);
    GpuQueue& q = *g.system.gpu();
    const std::vector<int32_t> none(64, 0);
    q.observe(none, 5);
    g.frame();
    CHECK(g.instance().alive());  // counted before its particles were on the GPU: says nothing
    q.mark_uploaded(q.requests[0].owner, 7);
    q.observe(none, 6);
    g.frame();
    CHECK(g.instance().alive());
    q.observe(none, 7);
    g.frame();
    CHECK(!g.instance().alive() && g.instance().live == 0 && q.held() == 0);
}

void test_events_read_back_reach_handlers_and_count_nobody() {
    GpuScene g(on_gpu("pop", 1.F), 3, {{omfx::EventTrigger::death, "pop", std::nullopt, 0, 0.F, 1.F, "popped", std::nullopt}});
    GpuQueue& q = *g.system.gpu();
    const float at[3] = {0, 1, 0}, velocity[3] = {};
    q.post(1 << 8, GpuQueue::kDeath, at, velocity);
    q.post((1 << 8) | kDerived, GpuQueue::kDeath, at, velocity);  // a sub-emitter's child sets nothing off
    g.frame();
    CHECK(g.events == 1 && g.instance().live == 3);
    for (size_t i = 0; i < GpuQueue::kInbox + 5; i++) q.post(1 << 8, GpuQueue::kDeath, at, velocity);
    CHECK(q.events_dropped == 5);
}

void test_gpu_effects_take_their_children_along() {
    System s(1024, 1);
    s.start_gpu();
    omfx::Effect parent = on_gpu("parent", 2.F);
    parent.sub_emitters = {{"child", omfx::Trigger::death, 1, 0.F, 0.F}};
    parent.max_live = 1000;
    const int32_t child = s.compile(still("child"), {});
    CHECK(!s.effect(child).gpu);
    const int32_t id = s.compile(parent, {child});
    CHECK(s.effect(id).gpu && s.effect(child).gpu);
    CHECK(s.effect(id).chain_life == 102.F && s.effect(id).gpu_capacity == 1024 && s.effect(child).gpu_capacity == kDefaultGpuCapacity);
    s.fall_back_to_cpu();
    CHECK(!s.effect(id).gpu && !s.effect(child).gpu && s.gpu() == nullptr);
}

// ---- documents ----------------------------------------------------------------------------------

void test_presets_are_valid_and_survive_files() {
    CHECK(effect_presets().size() == 17 && system_presets().size() == 3);
    for (const omfx::Effect& e : effect_presets()) {
        omfx::validate(e);
        CHECK(omfx::decode<omfx::Effect>(omfx::encode(e)) == e);
    }
    CHECK(omfx::read_effects(omfx::write_effects(effect_presets())) == effect_presets());
    for (omfx::Document d : system_presets()) {
        d.extensions = {{"game:x", "{\"a\":  [1,2 ] }"}};
        d.foreign_fields = {{"old", "[ 1 ,\"}\" ]"}};
        d.extra["game/data.bin"] = omfx::Bytes(3, std::byte{7});
        const omfx::Bytes file = omfx::write(d);
        CHECK(omfx::read(file) == d && omfx::write(omfx::read(file)) == file);
        CHECK(omfx::with_system_json(d, omfx::system_json(d)) == d);
        CHECK(omfx::decode<omfx::Document>(omfx::encode(d)) == d);
    }
}

// Broken files are refused, whatever is broken about them.
void test_damaged_files_are_refused() {
    const omfx::Bytes good = omfx::write(system_presets()[1]);
    uint32_t seed = 9;
    int refused = 0;
    for (int round = 0; round < 400; round++) {
        omfx::Bytes bad = good;
        for (int k = 0; k < 3; k++) {
            seed = seed * 1664525U + 1013904223U;
            bad[(seed >> 8U) % bad.size()] = static_cast<std::byte>(seed);
        }
        if (round % 4 == 0) bad.resize((seed >> 4U) % bad.size());
        mfx_bytes* read = mfx_document_read(at_of(bad), bytes_in(bad));
        refused += read == nullptr ? 1 : 0;
        mfx_bytes_free(read);
    }
    CHECK(refused > 200);
    omfx::Bytes wire = omfx::encode(system_presets()[1]);
    for (int round = 0; round < 400; round++) {
        omfx::Bytes cut(wire.begin(), wire.begin() + (round * 7) % static_cast<std::ptrdiff_t>(wire.size()));
        CHECK(mfx_document_write(at_of(cut), bytes_in(cut)) == nullptr);
    }
}

// ---- the C ABI ----------------------------------------------------------------------------------

void test_misuse_is_an_error() {
    CHECK(mfx_abi_version() == MFX_ABI_VERSION);
    CHECK(mfx_system_create(0, 1) == nullptr && mfx_last_code() == MFX_ERR_INVALID && says("capacity"));
    mfx_system* s = mfx_system_create(100, 1);
    CHECK(mfx_system_burst(s, 0, 0, 0, 0, 1) == MFX_ERR_ARG);
    CHECK(mfx_system_burst(nullptr, 0, 0, 0, 0, 1) == MFX_ERR_ARG);
    omfx::Effect bad = still("bad");
    bad.additive = 2.F;
    CHECK(compile_in(s, bad) == MFX_ERR_INVALID && says("additive"));
    omfx::Effect parent = still("parent");
    parent.sub_emitters = {{"x", omfx::Trigger::death, 1, 0.F, 0.F}};
    CHECK(compile_in(s, parent) == MFX_ERR_INVALID && compile_in(s, parent, {5}) == MFX_ERR_INVALID);
    const uint8_t junk[3] = {1, 2, 3};
    CHECK(mfx_system_compile(s, junk, 3, nullptr, 0) == MFX_ERR_ARG);
    CHECK(mfx_check(MFX_VALUE_DOCUMENT + 1, junk, 3) == MFX_ERR_ARG);
    const int32_t e = compile_in(s, still("fine"));
    CHECK(e == 0 && mfx_system_burst(s, e, 0, 0, 0, 7) == 7);

    mfx_world* w = mfx_world_create(s, 1);
    CHECK(w != nullptr && mfx_world_create(s, 1) == nullptr && mfx_last_code() == MFX_ERR_STATE);
    const omfx::Bytes fx = omfx::encode(omfx::single(still("fine"), 2));
    CHECK(mfx_world_compile(w, at_of(fx), bytes_in(fx), nullptr, 0) == MFX_ERR_INVALID);
    const int32_t id = mfx_world_compile(w, at_of(fx), bytes_in(fx), &e, 1);
    const int32_t slot = mfx_world_play(w, id, 0, 0, 0);
    CHECK(id == 0 && slot == 0 && mfx_world_play(w, id, 0, 0, 0) == MFX_ERR_FULL && mfx_world_play(w, 9, 0, 0, 0) == MFX_ERR_ARG);
    CHECK(mfx_instance_set(w, slot, 0, 1, 0, 0, 0) == MFX_ERR_INVALID && mfx_instance_raise(w, slot, 0) == MFX_ERR_INVALID);
    CHECK(mfx_instance_move(w, 3, 0, 0, 0) == MFX_ERR_STATE);
    CHECK(mfx_world_phase(w, 4, kDt) == MFX_ERR_ARG);

    // An emitter that is gone takes calls and does nothing.
    const int32_t emitter = mfx_emitter_create(s, e, 0, 0, 0);
    CHECK(mfx_emitter_state(s, emitter) == MFX_EMITTER_ACTIVE && mfx_emitter_rate(s, emitter, -1.F) == MFX_ERR_INVALID);
    CHECK(mfx_emitter_remove(s, emitter) == MFX_OK && mfx_emitter_state(s, emitter) == MFX_EMITTER_GONE);
    CHECK(mfx_emitter_burst(s, emitter, 5) == 0 && mfx_emitter_position(s, emitter, 1, 1, 1) == MFX_OK);
    CHECK(mfx_emitter_create(s, e, 0, 0, 0) != emitter);

    // Drawing needs GL; saying so is no crash.
    CHECK(mfx_renderer_create("v", "f") == nullptr && mfx_last_code() == MFX_ERR_GL);
    mfx_system_destroy(s);  // its world goes with it
}

void test_an_effect_that_spawns_itself_after_a_replacement() {
    mfx_system* s = mfx_system_create(1000, 1);
    omfx::Effect e = still("loop");
    e.lifetime = {0.05F, 0.05F};
    const int32_t id = compile_in(s, e);
    mfx_system_burst(s, id, 0, 0, 0, 1);
    e.sub_emitters = {{"loop", omfx::Trigger::death, 1, 0.F, 0.F}};
    const omfx::Bytes wire = omfx::encode(e);
    const int32_t itself = -1;
    CHECK(mfx_system_replace(s, id, at_of(wire), bytes_in(wire), &itself, 1) == MFX_OK);
    for (int i = 0; i < 30; i++) mfx_system_update(s, kDt);
    CHECK(mfx_system_effect_live(s, id) == 1);
    mfx_system_destroy(s);
}

}  // namespace

int main() {
    test_an_input_given_twice();
    test_curl_noise_neither_gathers_nor_thins();
    test_numbers_like_javas();
    test_the_collider_is_asked_in_batches();
    test_requests_carry_what_a_spawn_is();
    test_owners_are_done_when_the_gpu_counts_none();
    test_events_read_back_reach_handlers_and_count_nobody();
    test_gpu_effects_take_their_children_along();
    test_presets_are_valid_and_survive_files();
    test_damaged_files_are_refused();
    test_misuse_is_an_error();
    test_an_effect_that_spawns_itself_after_a_replacement();
    if (failures == 0) std::puts("particles: ok");
    return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
