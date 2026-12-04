// Cenda navigation (cn_*) conformance: cells from the physics cache, ground and air searches, the
// service (queue, budget, refusal, release), ground and air agents, probes and steering helpers.
// Route-for-route parity with the retired Java Wayfind core is pinned in engine-core (NavGoldenRoutesTest).
//
// ABI 3 (OpenMason #142): every scenario runs at the origin and again in worlds shifted to +-2^40
// (negative Y too) with every frame origin (physics, nav world, agents) moved there, so local
// positions — and the float math, which runs relative to an anchor near the frame — are identical.
// Then: signed unbounded Y, far positions without rebasing, and origin moves mid-search/mid-route.

#include "cenda/nav.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <tuple>
#include <vector>

// The Java binding (engine-core nav.CendaNav) hard-codes these layouts.
static_assert(sizeof(cn_world_desc) == 40, "cn_world_desc layout");
static_assert(sizeof(cn_air_profile) == 48, "cn_air_profile layout");
static_assert(sizeof(cn_ground_query) == 128, "cn_ground_query layout");
static_assert(sizeof(cn_air_query) == 120, "cn_air_query layout");
static_assert(sizeof(cn_body) == 64, "cn_body layout");
static_assert(sizeof(cn_agent_view) == 48, "cn_agent_view layout");
static_assert(sizeof(cn_ground_agent_desc) == 112, "cn_ground_agent_desc layout");
static_assert(sizeof(cn_air_agent_desc) == 104, "cn_air_agent_desc layout");
static_assert(sizeof(cn_reach_query) == 96, "cn_reach_query layout");
static_assert(sizeof(cn_reach_cell) == 40, "cn_reach_cell layout");
static_assert(sizeof(cn_flood_query) == 56, "cn_flood_query layout");
static_assert(sizeof(cn_flood_cell) == 32, "cn_flood_cell layout");
// ABI 5: no model yaw offset (models face -Z); collide_mask and step_height moved up.
static_assert(sizeof(cn_steering_desc) == 40 && offsetof(cn_steering_desc, max_shore_probe_cells) == 28 &&
                  offsetof(cn_steering_desc, collide_mask) == 32 && offsetof(cn_steering_desc, step_height) == 36,
              "cn_steering_desc layout");

namespace {

int failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                          \
        }                                                                        \
    } while (0)

bool near(double a, double b, double eps = 1e-4) { return std::fabs(a - b) <= eps; }

// The current scenario's world offset (absolute = offset + scenario coordinates); every frame origin
// is set to it, so scenario code reads as if at 0.
int64_t g_off[3] = {0, 0, 0};
int64_t X(int64_t x) { return x + g_off[0]; }
int64_t Y(int64_t y) { return y + g_off[1]; }
int64_t Z(int64_t z) { return z + g_off[2]; }

struct TestWorld {
    std::map<std::tuple<int64_t, int64_t, int64_t>, std::pair<uint16_t, uint16_t>> cells;
    bool unload_negative_x = false; // scenario x < 0 reports "not loaded"
    void set(int64_t x, int64_t y, int64_t z, uint16_t shape, uint16_t fluid = 0) {
        cells[{X(x), Y(y), Z(z)}] = {shape, fluid};
    }
    void clear(int64_t x, int64_t y, int64_t z) { cells.erase({X(x), Y(y), Z(z)}); }
    void floor(int64_t y, int64_t x0, int64_t x1, int64_t z0, int64_t z1, uint16_t shape) {
        for (int64_t x = x0; x <= x1; ++x)
            for (int64_t z = z0; z <= z1; ++z) set(x, y, z, shape);
    }
};

int32_t fill(void* user, int64_t x0, int64_t y0, int64_t z0, int32_t sx, int32_t sy, int32_t sz, uint16_t* shapes,
             uint16_t* fluids) {
    auto* w = static_cast<TestWorld*>(user);
    if (w->unload_negative_x && x0 - g_off[0] < 0) return 0;
    for (int y = 0; y < sy; ++y)
        for (int z = 0; z < sz; ++z)
            for (int x = 0; x < sx; ++x) {
                size_t i = static_cast<size_t>((y * sz + z) * sx + x);
                auto it = w->cells.find({x0 + x, y0 + y, z0 + z});
                shapes[i] = it == w->cells.end() ? 0 : it->second.first;
                fluids[i] = it == w->cells.end() ? 0 : it->second.second;
            }
    return 1;
}

constexpr uint32_t SOLID = 1u, PICK = 2u, LAVA = 4u;
constexpr uint32_t WATER = 1u;
constexpr uint16_t FULL = 1, SNOW1 = 2, FLOWER = 3, HOT = 4, HALF = 5;

struct Fixture {
    TestWorld tw;
    cp_world* physics = nullptr;
    cn_world* nav = nullptr;

    Fixture() {
        cp_world_desc d{};
        d.fill = fill;
        d.user = &tw;
        physics = cp_world_create(&d);
        cp_box full{0, 0, 0, 1, 1, 1};
        cp_box snow{0, 0, 0, 1, 0.125f, 1};
        cp_box half{0, 0, 0, 1, 0.5f, 1};
        cp_shape_define(physics, FULL, &full, 1, SOLID | PICK, 0);
        cp_shape_define(physics, SNOW1, &snow, 1, SOLID | PICK, CP_SHAPE_PARTIAL);
        cp_shape_define(physics, FLOWER, &full, 1, PICK, 0);
        cp_shape_define(physics, HOT, &full, 1, LAVA, 0);
        cp_shape_define(physics, HALF, &half, 1, SOLID | PICK, CP_SHAPE_PARTIAL);
        cp_fluid source{0.875f, 0, 0, 0, WATER, 0};
        cp_fluid_define(physics, 1, &source);
        cn_world_desc nd{};
        nd.physics = physics;
        nd.solid_mask = SOLID;
        nd.hazard_mask = LAVA;
        nd.fluid_mask = WATER;
        nd.min_y = Y(0);
        nd.max_y = Y(256);
        nd.max_in_flight = 4;
        nav = cn_world_create(&nd);
        CHECK(nav != nullptr);
        CHECK(cp_set_origin(physics, g_off[0], g_off[1], g_off[2]) == CP_OK);
        CHECK(cn_world_set_origin(nav, g_off[0], g_off[1], g_off[2]) == CN_OK);
    }
    ~Fixture() {
        cn_world_destroy(nav);
        cp_world_destroy(physics);
    }
    void invalidate() { cp_invalidate_all(physics); }
};

cn_ground_profile walker() {
    return cn_ground_profile{1.0f, 0, 0.5f, 1.125f, 1.5f, 3.0f, 0, 3.0f, 8.0f, 0.5f, 2.0f, 0.5f};
}

cn_limits limits(int32_t expansions = 600) { return cn_limits{expansions, 3.4e38f, 1.0f, 0}; }

cn_ground_query ground_query(double fx, double fy, double fz, double gx, double gy, double gz) {
    cn_ground_query q{};
    q.feet[0] = fx; q.feet[1] = fy; q.feet[2] = fz;
    q.goal[0] = gx; q.goal[1] = gy; q.goal[2] = gz;
    q.goal_radius = 0.0f;
    q.snap_down = 4;
    q.snap_up = 2;
    q.profile = walker();
    q.limits = limits();
    return q;
}

std::vector<double> run(cn_world* nav, int64_t id, cn_search_info& info) {
    CHECK(id > 0);
    CHECK(cn_search_poll(nav, id, &info) == 0 || info.status == CN_SEARCH_OUT_OF_RANGE);
    cn_world_step(nav, 1 << 30);
    CHECK(cn_search_poll(nav, id, &info) == 1);
    std::vector<double> pts(static_cast<size_t>(info.points) * 3);
    CHECK(cn_search_points(nav, id, pts.data(), info.points) == info.points);
    cn_search_release(nav, id);
    return pts;
}

void cells_come_from_the_physics_cache() {
    Fixture f;
    f.tw.set(0, 10, 0, FULL);
    f.tw.set(1, 10, 0, SNOW1);
    f.tw.set(2, 10, 0, FLOWER);
    f.tw.set(3, 10, 0, HOT);
    f.tw.set(4, 10, 0, 0, 1);
    float top = -1.0f;
    CHECK(cn_cell(f.nav, X(0), Y(10), Z(0), &top) == CN_CELL_SOLID && top == 1.0f);
    CHECK(cn_cell(f.nav, X(1), Y(10), Z(0), &top) == CN_CELL_SOLID && top == 0.125f);
    CHECK(cn_cell(f.nav, X(2), Y(10), Z(0), &top) == 0u);  // pickable, not solid: open
    CHECK(cn_cell(f.nav, X(3), Y(10), Z(0), &top) == CN_CELL_HAZARD);
    CHECK(cn_cell(f.nav, X(4), Y(10), Z(0), &top) == CN_CELL_LIQUID && top == 0.875f);
    CHECK(cn_cell(f.nav, X(5), Y(10), Z(0), &top) == 0u);
    CHECK(cn_cell(f.nav, X(0), Y(-1), Z(0), &top) == CN_CELL_UNKNOWN);
    CHECK(cn_cell(f.nav, X(0), Y(256), Z(0), &top) == CN_CELL_UNKNOWN);
    f.tw.unload_negative_x = true;
    CHECK(cn_cell(f.nav, X(-5), Y(10), Z(0), &top) == CN_CELL_UNKNOWN);
    // An edit reaches navigation through the physics invalidation, nothing else.
    f.tw.set(5, 10, 0, FULL);
    CHECK(cn_cell(f.nav, X(5), Y(10), Z(0), &top) == 0u);
    cp_invalidate_cell(f.physics, X(5), Y(10), Z(0));
    CHECK(cn_cell(f.nav, X(5), Y(10), Z(0), &top) == CN_CELL_SOLID);
}

void ground_routes() {
    Fixture f;
    f.tw.floor(63, -2, 20, -4, 4, FULL);
    cn_search_info info{};

    // Flat: the straight run collapses to its two ends, waypoints at cell centres on the floor.
    cn_ground_query flat = ground_query(0.5f, 64, 0.5f, 10.5f, 64, 0.5f);
    auto pts = run(f.nav, cn_search_ground(f.nav, &flat), info);
    CHECK(info.status == CN_SEARCH_FOUND && info.complete == 1);
    CHECK(info.points == 2);
    CHECK(near(pts[0], 0.5f) && near(pts[1], 64.0f) && near(pts[3], 10.5f) && near(pts[5], 0.5f));

    // A one-block step is a jump (within max_climb), a two-block wall is not: partial, ending at it.
    // A one-block step at x 5, then a two-block wall above it at x 6.
    for (int z = -4; z <= 4; ++z) {
        f.tw.set(5, 64, z, FULL);
        f.tw.set(6, 64, z, FULL);
        f.tw.set(6, 65, z, FULL);
        f.tw.set(6, 66, z, FULL);
    }
    f.invalidate();
    cn_ground_query q = ground_query(0.5f, 64, 0.5f, 10.5f, 64, 0.5f);
    pts = run(f.nav, cn_search_ground(f.nav, &q), info);
    CHECK(info.status == CN_SEARCH_PARTIAL_UNREACHABLE && info.complete == 0);
    CHECK(info.points >= 2);
    CHECK(near(pts[static_cast<size_t>(info.points - 1) * 3 + 1], 65.0f)); // standing on the step

    // A snow layer is stood on at its real height (the physics cell top), as a step.
    for (int z = -4; z <= 4; ++z) {
        f.tw.clear(5, 64, z);
        f.tw.clear(6, 64, z);
        f.tw.clear(6, 65, z);
        f.tw.clear(6, 66, z);
        f.tw.set(5, 64, z, SNOW1);
    }
    f.invalidate();
    cn_ground_query to_snow = ground_query(0.5f, 64, 0.5f, 5.5f, 64, 0.5f);
    pts = run(f.nav, cn_search_ground(f.nav, &to_snow), info);
    CHECK(info.status == CN_SEARCH_FOUND);
    CHECK(near(pts[static_cast<size_t>(info.points - 1) * 3], 5.5f));
    CHECK(near(pts[static_cast<size_t>(info.points - 1) * 3 + 1], 64.125f));

    // Hazards are walls; a corridor of lava forces a detour or a partial.
    for (int z = -4; z <= 4; ++z) {
        f.tw.clear(5, 64, z);
        f.tw.set(5, 63, z, HOT);
    }
    f.tw.set(5, 63, 4, FULL);
    f.invalidate();
    pts = run(f.nav, cn_search_ground(f.nav, &q), info);
    CHECK(info.status == CN_SEARCH_FOUND);
    bool detour = false;
    for (int i = 0; i < info.points; ++i) {
        if (near(pts[static_cast<size_t>(i) * 3 + 2], 4.5f)) detour = true;
    }
    CHECK(detour);

    // Unloaded ground is never routed over.
    Fixture g;
    g.tw.floor(63, -10, 10, -1, 1, FULL);
    g.tw.unload_negative_x = true;
    cn_ground_query back = ground_query(5.5f, 64, 0.5f, -5.5f, 64, 0.5f);
    run(g.nav, cn_search_ground(g.nav, &back), info);
    CHECK(info.status != CN_SEARCH_FOUND);
}

void water_costs_and_swimmers() {
    Fixture f;
    f.tw.floor(60, -2, 12, -2, 2, FULL);
    // A pond two deep between x 3..7: a walker cannot cross without swimming, a swimmer floats.
    for (int x = -2; x <= 12; ++x)
        for (int z = -2; z <= 2; ++z) {
            if (x >= 3 && x <= 7) {
                f.tw.set(x, 61, z, 0, 1);
                f.tw.set(x, 62, z, 0, 1);
            } else {
                f.tw.set(x, 61, z, FULL);
                f.tw.set(x, 62, z, FULL);
            }
        }
    cn_search_info info{};
    cn_ground_query q = ground_query(0.5f, 63, 0.5f, 10.5f, 63, 0.5f);
    q.profile.can_swim = 1;
    q.profile.wade_cost = 1.0f;
    q.profile.swim_cost = 1.2f;
    q.profile.fall_cost_per_block = 0.2f;
    auto pts = run(f.nav, cn_search_ground(f.nav, &q), info);
    CHECK(info.status == CN_SEARCH_FOUND);
    bool floated = false;
    for (int i = 0; i < info.points; ++i) {
        if (near(pts[static_cast<size_t>(i) * 3 + 1], 62.875f)) floated = true;
    }
    CHECK(floated);
    cn_ground_query w = ground_query(0.5f, 63, 0.5f, 10.5f, 63, 0.5f);
    run(f.nav, cn_search_ground(f.nav, &w), info);
    CHECK(info.status != CN_SEARCH_FOUND); // deep water: out of its depth
}

cn_air_profile flyer(double cruise) {
    return cn_air_profile{4, 0.35f, 0.5f, 0.15f, 1, 0.75f, cruise, Y(1), Y(254)};
}

void air_routes() {
    Fixture f;
    // A tall wall across the corridor with a hole at one side.
    for (int y = 60; y < 120; ++y)
        for (int z = -16; z < 16; ++z)
            if (!(z >= 8 && y < 80)) f.tw.set(20, y, z, FULL);
    cn_air_query q{};
    q.from[0] = 2; q.from[1] = 70; q.from[2] = 2;
    q.goal[0] = 40; q.goal[1] = 70; q.goal[2] = 2;
    q.goal_radius = 6.0f;
    q.goal_snap_cells = 2;
    q.profile = flyer(70.0f);
    q.limits = limits(3000);
    q.limits.heuristic_weight = 1.25f;
    cn_search_info info{};
    auto pts = run(f.nav, cn_search_air(f.nav, &q), info);
    CHECK(info.status == CN_SEARCH_FOUND);
    // Every waypoint is a cube centre and the route goes round the wall through the gap.
    bool through_gap = false;
    for (int i = 0; i < info.points; ++i) {
        double x = pts[static_cast<size_t>(i) * 3], z = pts[static_cast<size_t>(i) * 3 + 2];
        CHECK(near(std::fmod(x, 4.0), 2.0));
        if (z > 8.0f) through_gap = true;
    }
    CHECK(through_gap);

    // Out of range (beyond +-2^62 absolute) resolves at once.
    cn_air_query bad = q;
    bad.profile.cell_size = 1;
    CHECK(cn_world_set_origin(f.nav, (int64_t{1} << 62) - 10, 0, 0) == CN_OK);
    int64_t id = cn_search_air(f.nav, &bad);
    CHECK(id > 0);
    CHECK(cn_search_poll(f.nav, id, &info) == 1 && info.status == CN_SEARCH_OUT_OF_RANGE && info.points == 0);
    cn_search_release(f.nav, id);
    CHECK(cn_world_set_origin(f.nav, g_off[0], g_off[1], g_off[2]) == CN_OK);
}

void the_service_queues_refuses_and_releases() {
    Fixture f;
    f.tw.floor(63, -2, 20, -2, 2, FULL);
    cn_ground_query q = ground_query(0.5f, 64, 0.5f, 10.5f, 64, 0.5f);
    int64_t ids[4];
    for (auto& id : ids) id = cn_search_ground(f.nav, &q);
    CHECK(cn_search_ground(f.nav, &q) == 0); // max_in_flight 4
    cn_stats st{};
    cn_stats_get(f.nav, &st);
    CHECK(st.submitted == 4 && st.rejected == 1 && st.in_flight == 4);
    cn_search_release(f.nav, ids[1]); // cancel a queued one
    // A small budget runs one search per step (a search always runs to its own limit).
    CHECK(cn_world_step(f.nav, 1) == 1);
    cn_search_info info{};
    CHECK(cn_search_poll(f.nav, ids[0], &info) == 1);
    CHECK(cn_search_poll(f.nav, ids[2], &info) == 0);
    CHECK(cn_world_step(f.nav, 1 << 30) == 2);
    cn_stats_get(f.nav, &st);
    CHECK(st.completed == 3 && st.in_flight == 0);
    CHECK(cn_search_poll(f.nav, ids[1], &info) == CN_ERR_ARG);
    for (int64_t id : ids) cn_search_release(f.nav, id);
}

cn_ground_agent_desc agent_desc() {
    cn_ground_agent_desc d{};
    d.profile = walker();
    d.limits = cn_limits{600, 3.4e38f, 1.1f, 0};
    d.snap_down = 4;
    d.snap_up = 2;
    d.repath_interval = 1.0f;
    d.no_path_retry = 3.0f;
    d.saturated_retry = 0.5f;
    d.goal_drift = 2.0f;
    d.waypoint_radius = 0.7f;
    d.waypoint_vertical_slack = 1.6f;
    d.stuck_speed = 0.15f;
    d.stuck_seconds = 1.5f;
    d.jump_rise_margin = 0.05f;
    d.jump_approach = 1.5f;
    return d;
}

cn_steering_desc steering_desc(float hop_boost = 2.0f) {
    cn_steering_desc d{};
    d.rotation_speed = 180.0f;
    d.hop_boost_speed = hop_boost;
    d.hop_duration = 0.5f;
    d.jump_cooldown = 1.0f;
    d.swim_stroke_cooldown = 0.35f;
    d.obstacle_look_ahead = 0.15f;
    d.foot_probe_lift = 0.1f;
    d.max_shore_probe_cells = 3;
    d.collide_mask = SOLID;
    d.step_height = 0.5f;
    return d;
}

cn_body body_at(double x, double y, double z) {
    cn_body b{};
    b.x = x; b.y = y; b.z = z;
    b.yaw = 0.0f;
    b.leg_height = 0.5f;
    b.half_width = 0.4f;
    b.half_length = 0.6f;
    b.move_speed = 2.0f;
    b.speed_multiplier = 1.0f;
    b.water_speed_factor = 0.5f;
    b.swim_stroke_reach = 1.5f;
    b.flags = CN_BODY_ON_GROUND;
    return b;
}

void ground_agent_walks_a_route() {
    Fixture f;
    f.tw.floor(63, -2, 20, -2, 2, FULL);
    cn_ground_agent_desc d = agent_desc();
    cn_steering_desc sd = steering_desc();
    cn_steering* st = cn_steering_create(&sd);
    cn_body b = body_at(0.5f, 64.5f, 0.5f);
    cn_ground_agent* a = cn_ground_agent_create(&d, g_off, b.x, b.y, b.z);
    CHECK(a != nullptr);
    cn_agent_view v{};
    cn_apply out{};
    CHECK(cn_ground_agent_move_to(a, 8.5f, 64.0f, 0.5f, 1.0f, 1.0f, &v) == CN_OK);
    CHECK(v.status == CN_AGENT_SEARCHING && v.has_goal == 1);

    const float dt = 0.05f;
    // Tick 1 queues a search and holds position.
    cn_ground_agent_tick(a, st, f.nav, f.physics, &b, dt, &out, &v);
    CHECK(v.status == CN_AGENT_SEARCHING);
    CHECK((out.apply & CN_APPLY_VELOCITY) != 0u && out.vx == 0.0f && out.vz == 0.0f);
    cn_world_step(f.nav, 1 << 30);
    // Tick 2 adopts the route and walks it: +X, turning the model's -Z front onto it.
    cn_ground_agent_tick(a, st, f.nav, f.physics, &b, dt, &out, &v);
    CHECK(v.status == CN_AGENT_FOLLOWING && v.path_points >= 2);
    CHECK(near(out.vx, 2.0f) && near(out.vz, 0.0f));
    CHECK((out.apply & CN_APPLY_YAW) != 0u && near(out.yaw, -9.0f)); // 180 deg/s * 0.05, the short way to 270
    double route[30];
    int32_t complete = 0;
    CHECK(cn_ground_agent_path(a, route, 10, &complete) == v.path_points && complete == 1);

    int arrived_at = -1;
    for (int tick = 0; tick < 200; ++tick) {
        b.yaw = out.yaw;
        if (out.apply & CN_APPLY_VELOCITY) {
            b.x += out.vx * dt;
            b.z += out.vz * dt;
        }
        cn_world_step(f.nav, 1 << 30);
        cn_ground_agent_tick(a, st, f.nav, f.physics, &b, dt, &out, &v);
        if (v.status == CN_AGENT_ARRIVED) {
            arrived_at = tick;
            break;
        }
    }
    CHECK(arrived_at > 0);
    // The goal radius (1) ends the route one cell short of the goal cell; arrival is within the
    // waypoint radius of that end.
    CHECK(std::fabs(b.x - 7.5f) < 0.7f);

    // Stop: idle, no goal, a stop to apply.
    cn_ground_agent_stop(a, f.nav, &out, &v);
    CHECK(v.status == CN_AGENT_IDLE && v.has_goal == 0 && (out.apply & CN_APPLY_VELOCITY) != 0u);
    cn_ground_agent_destroy(a);
    cn_steering_destroy(st);
}

void ground_agent_jumps_and_gets_unstuck() {
    Fixture f;
    f.tw.floor(63, -2, 20, -2, 2, FULL);
    for (int z = -2; z <= 2; ++z) f.tw.set(3, 64, z, FULL); // a one-block step across the way
    cn_ground_agent_desc d = agent_desc();
    cn_steering_desc sd = steering_desc(3.0f);
    cn_steering* st = cn_steering_create(&sd);
    cn_body b = body_at(1.5f, 64.5f, 0.5f);
    cn_ground_agent* a = cn_ground_agent_create(&d, g_off, b.x, b.y, b.z);
    cn_agent_view v{};
    cn_apply out{};
    cn_ground_agent_move_to(a, 8.5f, 65.0f, 0.5f, 1.0f, 1.0f, &v);
    const float dt = 0.05f;
    cn_ground_agent_tick(a, st, f.nav, f.physics, &b, dt, &out, &v);
    cn_world_step(f.nav, 1 << 30);
    cn_ground_agent_tick(a, st, f.nav, f.physics, &b, dt, &out, &v); // adopts the route at x 1.5
    CHECK(v.status == CN_AGENT_FOLLOWING);
    CHECK((out.apply & CN_APPLY_JUMP) == 0u);
    b.x = 2.45f; // right at the step's face
    cn_ground_agent_tick(a, st, f.nav, f.physics, &b, dt, &out, &v);
    CHECK(v.status == CN_AGENT_FOLLOWING);
    CHECK((out.apply & CN_APPLY_JUMP) != 0u); // the obstacle probe (and the planned rise) jump
    CHECK(near(out.vx, 3.0f)); // the hop boost applies in the tick of the jump

    // Pinned in place while following: wedged after stuck_seconds, path dropped, replanning.
    int stuck_at = -1;
    for (int tick = 0; tick < 60; ++tick) {
        b.flags = CN_BODY_ON_GROUND;
        cn_world_step(f.nav, 1 << 30);
        cn_ground_agent_tick(a, st, f.nav, f.physics, &b, dt, &out, &v);
        if (v.status == CN_AGENT_STUCK) {
            stuck_at = tick;
            break;
        }
    }
    CHECK(stuck_at > 20 && stuck_at < 40);
    CHECK(v.path_points == 0);

    // From water the probe looks for a shore a stroke can top.
    b.flags = CN_BODY_IN_WATER;
    cn_ground_agent_replan(a, f.nav, &v);
    for (int tick = 0; tick < 40; ++tick) {
        cn_world_step(f.nav, 1 << 30);
        cn_ground_agent_tick(a, st, f.nav, f.physics, &b, dt, &out, &v);
        if (out.apply & CN_APPLY_SWIM_UP) break;
    }
    CHECK((out.apply & CN_APPLY_SWIM_UP) != 0u);
    cn_ground_agent_destroy(a);
    cn_steering_destroy(st);
}

void a_world_swap_drops_the_pending_search() {
    Fixture f;
    f.tw.floor(63, -2, 20, -2, 2, FULL);
    Fixture g;
    cn_ground_agent_desc d = agent_desc();
    cn_steering_desc sd = steering_desc();
    cn_steering* st = cn_steering_create(&sd);
    cn_body b = body_at(0.5f, 64.5f, 0.5f);
    cn_ground_agent* a = cn_ground_agent_create(&d, g_off, b.x, b.y, b.z);
    cn_agent_view v{};
    cn_apply out{};
    cn_ground_agent_move_to(a, 8.5f, 64.0f, 0.5f, 1.0f, 1.0f, &v);
    cn_ground_agent_tick(a, st, f.nav, f.physics, &b, 0.05f, &out, &v);
    cn_world_step(f.nav, 1 << 30);
    // The next tick is in another world: the result from the first is not adopted.
    cn_ground_agent_tick(a, st, g.nav, g.physics, &b, 0.05f, &out, &v);
    CHECK(v.status != CN_AGENT_FOLLOWING);
    // No service at all: no route, a long back-off.
    cn_ground_agent_tick(a, st, nullptr, nullptr, &b, 1.1f, &out, &v);
    CHECK(v.status == CN_AGENT_NO_PATH);
    cn_ground_agent_destroy(a);
    cn_steering_destroy(st);
}

void air_agent_flies_to_the_horizon() {
    Fixture f;
    cn_air_agent_desc d{};
    d.profile = flyer(0.0f);
    d.limits = cn_limits{3000, 3.4e38f, 1.25f, 0};
    d.plan_range = 112.0f;
    d.replan_travel = 32.0f;
    d.replan_interval = 1.5f;
    d.no_path_retry = 3.0f;
    d.saturated_retry = 0.5f;
    d.waypoint_radius = 4.0f;
    d.goal_radius = 6.0f;
    d.goal_snap_cells = 2;
    cn_air_agent* a = cn_air_agent_create(&d, g_off, 0.0, 90.0, 0.0);
    CHECK(a != nullptr);
    cn_agent_view v{};
    cn_air_agent_move_to(a, 500.0f, 90.0f, 0.0f, &v);
    double target[3];
    // No route yet: the horizon along the bearing at cruise altitude.
    cn_air_agent_steer_target(a, 0.0f, 90.0f, 0.0f, target);
    CHECK(near(target[0], 112.0f) && near(target[1], 90.0f) && near(target[2], 0.0f));
    cn_air_agent_tick(a, f.nav, 0.0f, 90.0f, 0.0f, 0.05f, &v);
    CHECK(v.status == CN_AGENT_SEARCHING && v.route_status == CN_ROUTE_NONE);
    cn_world_step(f.nav, 1 << 30);
    cn_air_agent_tick(a, f.nav, 0.0f, 90.0f, 0.0f, 0.05f, &v);
    CHECK(v.status == CN_AGENT_FOLLOWING && v.path_points >= 1);
    CHECK(v.route_status == CN_SEARCH_FOUND); // open sky: the horizon is reached
    cn_air_agent_steer_target(a, 0.0f, 90.0f, 0.0f, target);
    CHECK(target[0] > 4.0 && near(std::fmod(target[0], 4.0), 2.0));
    cn_air_agent_stop(a, f.nav, &v);
    CHECK(v.status == CN_AGENT_IDLE && v.has_goal == 0 && v.path_points == 0 && v.route_status == CN_ROUTE_NONE);
    cn_air_agent_destroy(a);
}

void probes_and_steering() {
    Fixture f;
    f.tw.floor(63, -2, 2, -2, 2, FULL);
    f.tw.set(0, 64, 0, SNOW1);     // a layer does not block
    f.tw.set(1, 64, 0, FULL);
    f.tw.set(1, 70, 0, FULL);
    f.tw.set(2, 64, 0, 0, 1);
    CHECK(cn_probe_ground_level(f.physics, 0.5f, 0.5f, 66.0f, 5, 10, SOLID) == 64.0f);
    CHECK(cn_probe_ground_level(f.physics, 1.5f, 0.5f, 66.0f, 5, 10, SOLID) == 71.0f);
    CHECK(std::isinf(cn_probe_ground_level(f.physics, 9.5f, 9.5f, 66.0f, 5, 10, SOLID)));
    CHECK(cn_probe_fluid_top(f.physics, 2.5f, 64.5f, 0.5f, 1, 3, WATER) == 65.0f);
    CHECK(std::isinf(cn_probe_fluid_top(f.physics, 0.5f, 64.5f, 0.5f, 1, 3, WATER)));
    CHECK(cn_probe_clear(f.physics, 0.5f, 65.5f, 0.5f, 0.4f, SOLID) == 1);
    CHECK(cn_probe_clear(f.physics, 1.5f, 65.5f, 0.5f, 0.6f, SOLID) == 0);
    CHECK(cn_probe_column_peak(f.physics, 1.5f, 0.5f, 66.0f, 32, SOLID) == 71.0f);

    // Models face -Z: the yaw toward (dx, dz) is atan2(dx, dz) + 180, unwrapped.
    CHECK(near(cn_steer_yaw_for(1.0f, 0.0f), 270.0f));
    CHECK(near(cn_steer_yaw_for(0.0f, -1.0f), 360.0f));
    CHECK(near(cn_steer_yaw_for(0.0f, 1.0f), 180.0f));
    CHECK(near(cn_steer_yaw_for(-1.0f, 0.0f), 90.0f));
    CHECK(near(cn_steer_turn(170.0f, -170.0f, 5.0f), 175.0f)); // shortest arc across 180
    CHECK(near(cn_steer_turn(10.0f, 12.0f, 5.0f), 12.0f));
    CHECK(near(cn_steer_yaw_error(350.0f, 10.0f), 20.0f));
}

void steering_on_its_own() {
    Fixture f;
    f.tw.floor(63, -2, 4, -2, 2, FULL);
    f.tw.set(2, 64, 0, FULL);
    cn_steering_desc sd = steering_desc(3.0f);
    cn_steering* st = cn_steering_create(&sd);
    cn_body b = body_at(1.5f, 64.5f, 0.5f); // the probe reaches 0.55 past the centre: cell x 2
    cn_apply out{};
    // Straight at the block: turn (the short way), hop, and the boost applies at once.
    CHECK(cn_steering_steer(st, f.physics, &b, 1.0f, 0.0f, 1.0f, 0.1f, 1, &out) == CN_OK);
    CHECK((out.apply & CN_APPLY_JUMP) != 0u && near(out.vx, 3.0f) && near(out.yaw, -18.0f));
    // The cooldown holds a second hop, and the request API says so.
    CHECK(cn_steering_request_jump(st, &b, &out) == 0);
    CHECK(cn_steering_tick(st, 1, 1.5f) == CN_OK);
    CHECK(cn_steering_request_jump(st, &b, &out) == 1 && (out.apply & CN_APPLY_JUMP) != 0u);
    // Without allow_jump: no hop, base speed * route * own multiplier.
    cn_steering_tick(st, 1, 1.5f);
    b.speed_multiplier = 0.5f;
    CHECK(cn_steering_steer(st, f.physics, &b, 0.0f, 1.0f, 2.0f, 0.1f, 0, &out) == CN_OK);
    CHECK((out.apply & CN_APPLY_JUMP) == 0u && near(out.vz, 2.0f) && near(out.vx, 0.0f));
    // In water: slowed, and the request is a stroke.
    b.flags = CN_BODY_IN_WATER;
    b.speed_multiplier = 1.0f;
    CHECK(cn_steering_steer(st, f.physics, &b, 0.0f, 1.0f, 1.0f, 0.1f, 0, &out) == CN_OK);
    CHECK(near(out.vz, 1.0f)); // 2 * 0.5 water factor
    CHECK(cn_steering_request_jump(st, &b, &out) == 1 && (out.apply & CN_APPLY_SWIM_UP) != 0u);
    cn_steering_destroy(st);
}

void flood_reaches_face_neighbours_breadth_first() {
    TestWorld tw;
    cp_world_desc d{};
    d.fill = fill;
    d.user = &tw;
    cp_world* physics = cp_world_create(&d);
    cp_set_origin(physics, g_off[0], g_off[1], g_off[2]);
    constexpr uint32_t LEAF = 8u, LOG = 16u;
    constexpr uint16_t LEAF_SHAPE = 1, LOG_SHAPE = 2, STONE = 3;
    cp_box full{0, 0, 0, 1, 1, 1};
    cp_shape_define(physics, LEAF_SHAPE, &full, 1, SOLID | LEAF, 0);
    cp_shape_define(physics, LOG_SHAPE, &full, 1, SOLID | LOG, 0);
    cp_shape_define(physics, STONE, &full, 1, SOLID, 0);
    // A log at the origin, a line of leaves along +x, one leaf touching the line only diagonally,
    // stone the flood must not enter, and a leaf below the floor.
    tw.set(0, 5, 0, LOG_SHAPE);
    for (int x = 1; x <= 4; ++x) tw.set(x, 5, 0, LEAF_SHAPE);
    tw.set(2, 6, 1, LEAF_SHAPE);   // diagonal to (2,5,0): not connected
    tw.set(0, 6, 0, STONE);
    tw.set(0, 4, 0, LEAF_SHAPE);   // below min_y 5: never entered
    cn_flood_query q{X(0), Y(5), Z(0), 3, 100, LEAF | LOG, 0, Y(5), Y(256)};
    cn_flood_cell out[64];
    int32_t n = cn_flood(physics, &q, out, 64);
    CHECK(n == 4); // the log and the leaves at distance 1..3
    CHECK(out[0].x == X(0) && out[0].category == (SOLID | LOG));
    for (int i = 1; i < 4; ++i) {
        CHECK(out[i].x == X(i) && out[i].y == Y(5) && out[i].z == Z(0) && out[i].category == (SOLID | LEAF));
    }
    // The start expands whatever it holds (an emptied trunk cell), and the cap bounds the work.
    cn_flood_query empty_start{X(1), Y(6), Z(0), 6, 2, LEAF | LOG, 0, Y(0), Y(256)};
    CHECK(cn_flood(physics, &empty_start, out, 64) == 2);
    CHECK(out[0].category == 0u && out[1].x == X(1) && out[1].y == Y(5));
    // Breadth-first: from the middle of the line, both neighbours come before anything farther.
    cn_flood_query mid{X(2), Y(5), Z(0), 6, 100, LEAF | LOG, 0, Y(0), Y(256)};
    n = cn_flood(physics, &mid, out, 64);
    CHECK(n == 6);
    CHECK(out[1].x == X(3) && out[2].x == X(1)); // +x first, then -x
    CHECK(cn_flood(physics, nullptr, out, 64) == CN_ERR_ARG);
    cp_world_destroy(physics);
}

void a_full_block_stepper_never_hops() {
    Fixture f;
    f.tw.floor(63, -2, 4, -2, 2, FULL);
    f.tw.set(2, 64, 0, FULL);
    cn_steering_desc sd = steering_desc(3.0f);
    sd.step_height = 1.0f;
    cn_steering* st = cn_steering_create(&sd);
    cn_body b = body_at(1.5f, 64.5f, 0.5f);
    cn_apply out{};
    CHECK(cn_steering_steer(st, f.physics, &b, 1.0f, 0.0f, 1.0f, 0.1f, 1, &out) == CN_OK);
    CHECK((out.apply & CN_APPLY_JUMP) == 0u); // the step carries it up
    CHECK(near(out.vx, 2.0f));
    cn_steering_destroy(st);
}

void a_glider_holds_over_a_waypoint_below_it() {
    Fixture f;
    f.tw.floor(63, -2, 12, -2, 2, FULL);
    cn_ground_agent_desc d = agent_desc();
    d.profile.max_fall = 20.0f;
    cn_steering_desc sd = steering_desc();
    cn_steering* st = cn_steering_create(&sd);
    // Floating 4 blocks up, right over the route's first waypoint (its own column).
    cn_body b = body_at(0.5f, 68.5f, 0.5f);
    b.flags = CN_BODY_GLIDING;
    cn_ground_agent* a = cn_ground_agent_create(&d, g_off, b.x, b.y, b.z);
    cn_agent_view v{};
    cn_apply out{};
    cn_ground_agent_move_to(a, 0.5f, 64.0f, 0.5f, 0.0f, 1.0f, &v);
    cn_ground_agent_tick(a, st, f.nav, f.physics, &b, 0.05f, &out, &v);
    cn_world_step(f.nav, 1 << 30);
    // 0.3 off the waypoint horizontally and 4 above it: a glider holds and sinks onto it.
    b.x = 0.2f;
    cn_ground_agent_tick(a, st, f.nav, f.physics, &b, 0.05f, &out, &v);
    CHECK(v.status == CN_AGENT_FOLLOWING && v.path_points == 1);
    CHECK((out.apply & CN_APPLY_VELOCITY) != 0u && out.vx == 0.0f && out.vz == 0.0f);
    CHECK((out.apply & CN_APPLY_YAW) == 0u); // held, not steered
    // The same body without the flag steers at the waypoint.
    b.flags = 0;
    cn_ground_agent_tick(a, st, f.nav, f.physics, &b, 0.05f, &out, &v);
    CHECK((out.apply & CN_APPLY_YAW) != 0u && out.vx > 0.0f);
    cn_ground_agent_destroy(a);
    cn_steering_destroy(st);
}

void reach_floods_the_ground_moves_cheapest_first() {
    Fixture f;
    f.tw.floor(63, 0, 8, 0, 8, FULL);
    for (int z = 0; z <= 7; ++z) {          // a wall at x 4, open at z 8
        f.tw.set(4, 64, z, FULL);
        f.tw.set(4, 65, z, FULL);
    }
    cn_reach_query q{};
    q.feet[0] = 0.5; q.feet[1] = 64.0; q.feet[2] = 0.5;
    q.snap_down = 4;
    q.snap_up = 2;
    q.radius = 16;
    q.max_cells = 1000;
    q.max_cost = 3.4e38f;
    q.profile = walker();
    std::vector<cn_reach_cell> cells(200);
    int32_t n = cn_reach_ground(f.nav, &q, cells.data(), 200);
    // 9x9 floor minus the 8 wall cells: 73 standable cells, all reachable through the gap.
    CHECK(n == 73);
    CHECK(cells[0].x == X(0) && cells[0].z == Z(0) && cells[0].parent == -1 && cells[0].cost == 0.0f);
    bool far_side = false, ordered = true;
    for (int32_t i = 1; i < n; ++i) {
        CHECK(cells[static_cast<size_t>(i)].parent >= 0 && cells[static_cast<size_t>(i)].parent < i);
        if (cells[static_cast<size_t>(i)].cost < cells[static_cast<size_t>(i - 1)].cost - 1e-4f) ordered = false;
        if (cells[static_cast<size_t>(i)].x == X(8) && cells[static_cast<size_t>(i)].z == Z(0)) {
            far_side = true;
            CHECK(cells[static_cast<size_t>(i)].cost > 16.0f); // round through the gap
        }
        CHECK(near(cells[static_cast<size_t>(i)].surface, 64.0f));
    }
    CHECK(ordered && far_side);
    q.radius = 2;
    CHECK(cn_reach_ground(f.nav, &q, cells.data(), 200) == 9); // columns 0..2 x 0..2
    q.max_cells = 5;
    CHECK(cn_reach_ground(f.nav, &q, cells.data(), 200) == 5);
    q.feet[1] = 40.0; // buried: nowhere to stand
    CHECK(cn_reach_ground(f.nav, &q, cells.data(), 200) == 0);
    q.max_cells = 0;
    CHECK(cn_reach_ground(f.nav, &q, cells.data(), 200) == CN_ERR_ARG);
}

// ---- CN_LIMITS_VERTICAL_BOUND (ABI 4) -----------------------------------------------------------

// A plateau (floor 63, 61 x 61) with a trench at z 0 whose floor drops 3 blocks per cell along +x for
// `steps` cells: the only way down to (steps, 64 - 3 * steps). The goal lies far below and a few
// cells across, so the octile heuristic is small everywhere on the plateau.
void build_ledge_shaft(TestWorld& tw, int steps) {
    tw.floor(63, -30, 30, -30, 30, FULL);
    for (int k = 1; k <= steps; ++k) {
        tw.clear(k, 63, 0);
        tw.set(k, 63 - 3 * k, 0, FULL);
    }
}

void vertical_bound_finds_a_deep_goal() {
    Fixture f;
    const int steps = 20;
    build_ledge_shaft(f.tw, steps);
    const double goal_y = 64.0 - 3.0 * steps;
    cn_search_info off{}, on{}, best{};

    // Today's heuristic: the plateau floods and 600 expansions end partial.
    cn_ground_query q = ground_query(0.5, 64, 0.5, steps + 0.5, goal_y, 0.5);
    q.limits = cn_limits{600, 3.4e38f, 1.1f, 0};
    run(f.nav, cn_search_ground(f.nav, &q), off);
    CHECK(off.status == CN_SEARCH_PARTIAL_BUDGET && off.expansions == 600);

    // The optimum (weight 1, no budget to speak of).
    cn_ground_query opt = q;
    opt.limits = cn_limits{1 << 22, 3.4e38f, 1.0f, 0};
    run(f.nav, cn_search_ground(f.nav, &opt), best);
    CHECK(best.status == CN_SEARCH_FOUND);

    // With the vertical bound: found within the same 600, far fewer expansions, within the weight.
    cn_ground_query vq = q;
    vq.limits.flags = static_cast<int32_t>(CN_LIMITS_VERTICAL_BOUND);
    auto pts = run(f.nav, cn_search_ground(f.nav, &vq), on);
    CHECK(on.status == CN_SEARCH_FOUND && on.complete == 1);
    CHECK(on.expansions * 4 < best.expansions);
    CHECK(on.cost <= best.cost * 1.1f + 1e-4f);
    CHECK(near(pts[static_cast<size_t>(on.points - 1) * 3 + 1], goal_y));

    // Weight 1 with the bound: still the optimum (admissible), in far fewer expansions.
    cn_ground_query vopt = opt;
    vopt.limits.flags = static_cast<int32_t>(CN_LIMITS_VERTICAL_BOUND);
    cn_search_info vbest{};
    run(f.nav, cn_search_ground(f.nav, &vopt), vbest);
    CHECK(vbest.status == CN_SEARCH_FOUND && std::fabs(vbest.cost - best.cost) <= 1e-4f);
    CHECK(vbest.expansions * 4 < best.expansions);

    // Upward: out of a wide pit 30 deep (floor 33, x and z -40..40) by a staircase of 1-block rises
    // (jumps) at z 0 from x 11 to the rim at x 41.
    Fixture g;
    g.tw.floor(63, -45, 50, -45, 45, FULL);
    for (int x = -40; x <= 40; ++x)
        for (int z = -40; z <= 40; ++z) {
            g.tw.clear(x, 63, z);
            g.tw.set(x, 33, z, FULL);
        }
    for (int k = 1; k <= 30; ++k)
        for (int y = 34; y <= 33 + k; ++y) g.tw.set(10 + k, y, 0, FULL);
    cn_ground_query up = ground_query(10.5, 34, 0.5, 42.5, 64, 0.5);
    up.limits = cn_limits{1 << 22, 3.4e38f, 1.0f, 0};
    cn_search_info uoff{}, uon{};
    run(g.nav, cn_search_ground(g.nav, &up), uoff);
    up.limits.flags = static_cast<int32_t>(CN_LIMITS_VERTICAL_BOUND);
    run(g.nav, cn_search_ground(g.nav, &up), uon);
    CHECK(uoff.status == CN_SEARCH_FOUND && uon.status == CN_SEARCH_FOUND);
    CHECK(std::fabs(uon.cost - uoff.cost) <= 1e-4f);
    CHECK(uon.expansions < uoff.expansions);

    // Unknown flag bits are refused.
    cn_ground_query bad = q;
    bad.limits.flags = 2;
    CHECK(cn_search_ground(f.nav, &bad) == 0);
    cn_ground_agent_desc ad = agent_desc();
    ad.limits.flags = 6;
    CHECK(cn_ground_agent_create(&ad, nullptr, 0, 0, 0) == nullptr);
}

// The bound is admissible: on random terrain (cliffs, partial blocks, ponds, ledges over caves), every
// weight-1 search with the bound costs exactly what the plain search costs, and a weighted one never
// more than weight times that.
void vertical_bound_is_admissible() {
    uint64_t seed = 0x9e3779b97f4a7c15u;
    auto next = [&seed](int n) {
        seed = seed * 6364136223846793005u + 1442695040888963407u;
        return static_cast<int>((seed >> 33) % static_cast<uint64_t>(n));
    };
    int compared = 0, bounded = 0, fewer = 0;
    for (int world = 0; world < 6; ++world) {
        Fixture f;
        const int size = 20;
        int height[size][size];
        for (int x = 0; x < size; ++x)
            for (int z = 0; z < size; ++z) {
                // Terraces: a few blocks of variation plus big cliffs every few columns.
                // Ground rising along +x (a block every 3 cells, or every cell: a hillside of jumps), plus
                // noise, cliffs here and there.
                const int rise = world % 2 == 0 ? x / 3 : x;
                height[x][z] = 40 + rise + next(2) + (next(12) == 0 ? 2 + next(4) : 0);
                for (int y = 36; y <= height[x][z]; ++y) f.tw.set(x, y, z, FULL);
                const int top = next(10);
                if (top == 0) f.tw.set(x, height[x][z] + 1, z, SNOW1);
                if (top == 1) f.tw.set(x, height[x][z] + 1, z, HALF);
                if (top == 2) { // a pond cell one or two deep
                    f.tw.set(x, height[x][z], z, 0, 1);
                    if (next(2) == 0) f.tw.set(x, height[x][z] - 1, z, 0, 1);
                }
                if (top == 3) f.tw.set(x, height[x][z] + 1, z, HOT);
                // Ledges hanging over the columns (caves under them).
                if (next(8) == 0) f.tw.set(x, height[x][z] + 3 + next(6), z, FULL);
            }
        for (int profile = 0; profile < 2; ++profile) {
            for (int query = 0; query < 60; ++query) {
                const int sx = next(size), sz = next(size), gx = next(size), gz = next(size);
                cn_ground_query q = ground_query(sx + 0.5, height[sx][sz] + 1.0, sz + 0.5, gx + 0.5,
                                                 height[gx][gz] + 1.0 + next(3), gz + 0.5);
                if (profile == 1) {
                    q.profile.can_swim = 1;
                    q.profile.wade_cost = 1.5f;
                    q.profile.swim_cost = 2.5f;
                    q.profile.max_fall = 5.0f;
                    q.profile.max_climb = 1.6f;
                    q.profile.step_cost = 0.0f;
                    q.profile.fall_cost_per_block = 0.1f;
                }
                const float radii[4] = {0.0f, 1.0f, 1.5f, 2.5f};
                q.goal_radius = radii[next(4)];
                q.limits = cn_limits{1 << 22, 3.4e38f, 1.0f, 0};
                cn_search_info off{}, on{}, weighted{};
                run(f.nav, cn_search_ground(f.nav, &q), off);
                q.limits.flags = static_cast<int32_t>(CN_LIMITS_VERTICAL_BOUND);
                run(f.nav, cn_search_ground(f.nav, &q), on);
                q.limits.heuristic_weight = 1.5f;
                run(f.nav, cn_search_ground(f.nav, &q), weighted);
                CHECK((off.status == CN_SEARCH_FOUND) == (on.status == CN_SEARCH_FOUND));
                CHECK((off.status == CN_SEARCH_FOUND) == (weighted.status == CN_SEARCH_FOUND));
                if (off.status != CN_SEARCH_FOUND || on.status != CN_SEARCH_FOUND) continue;
                ++compared;
                if (std::fabs(on.cost - off.cost) > 1e-3f * std::max(1.0f, off.cost)) {
                    std::fprintf(stderr, "vertical bound overestimates: world %d query %d: %g vs %g\n", world,
                                 query, static_cast<double>(on.cost), static_cast<double>(off.cost));
                    ++failures;
                }
                // Weighted: within the weight of the optimum. Only for radius 0: the octile term measures
                // to the goal cell, not to the arrival sphere, so with a radius the plain search can
                // already overshoot weight x optimum (pre-existing, flag or not).
                if (q.goal_radius == 0.0f) CHECK(weighted.cost <= off.cost * 1.5f + 1e-3f);
                if (on.expansions != off.expansions) ++bounded;
                if (on.expansions < off.expansions) ++fewer;
            }
        }
    }
    // The comparison must have had something to compare, and the bound must have done something.
    CHECK(compared > 400 && bounded > 80 && fewer * 10 >= bounded * 9);
}

// cn_agent_view.route_status: none, then the status of the search behind the adopted route.
void agent_view_reports_the_route_status() {
    Fixture f;
    f.tw.floor(63, -2, 30, -6, 6, FULL);
    // A sealed box around (20, 64, 0): walls three high, a roof.
    for (int x = 18; x <= 22; ++x)
        for (int z = -2; z <= 2; ++z)
            for (int y = 64; y <= 67; ++y) {
                bool wall = x == 18 || x == 22 || z == -2 || z == 2 || y == 67;
                if (wall) f.tw.set(x, y, z, FULL);
            }
    cn_ground_agent_desc d = agent_desc();
    cn_steering_desc sd = steering_desc();
    cn_steering* st = cn_steering_create(&sd);
    const double dt = 0.05;

    // Sets the goal and ticks (body standing still) until a route is adopted.
    auto adopt = [&](cn_ground_agent* a, cn_body& b, double gx, cn_agent_view& v) {
        cn_apply out{};
        cn_ground_agent_move_to(a, gx, 64.0, 0.5, 1.0f, 1.0f, &v);
        CHECK(v.route_status == CN_ROUTE_NONE);
        for (int tick = 0; tick < 100; ++tick) {
            cn_ground_agent_tick(a, st, f.nav, f.physics, &b, static_cast<float>(dt), &out, &v);
            if (v.status != CN_AGENT_SEARCHING) break;
            CHECK(v.route_status == CN_ROUTE_NONE);
            cn_world_step(f.nav, 1 << 30);
        }
    };

    // A reachable goal: FOUND.
    cn_body b = body_at(0.5, 64.5, 0.5);
    cn_ground_agent* a = cn_ground_agent_create(&d, g_off, b.x, b.y, b.z);
    cn_agent_view v{};
    adopt(a, b, 10.5, v);
    CHECK(v.status == CN_AGENT_FOLLOWING && v.route_status == CN_SEARCH_FOUND);
    double route[64];
    int32_t complete = 0;
    cn_ground_agent_path(a, route, 20, &complete);
    CHECK(complete == 1);
    cn_apply out{};
    cn_ground_agent_stop(a, f.nav, &out, &v);
    CHECK(v.route_status == CN_ROUTE_NONE);

    // Inside the sealed box: the agent walks the partial chain to the wall, and says so.
    adopt(a, b, 20.5, v);
    CHECK(v.status == CN_AGENT_FOLLOWING && v.route_status == CN_SEARCH_PARTIAL_UNREACHABLE);
    cn_ground_agent_path(a, route, 20, &complete);
    CHECK(complete == 0);
    cn_ground_agent_stop(a, f.nav, &out, &v);
    cn_ground_agent_destroy(a);

    // Out of budget: a 3-expansion search towards a far goal ends partial for want of expansions.
    cn_ground_agent_desc small = d;
    small.limits.max_expansions = 3;
    a = cn_ground_agent_create(&small, g_off, b.x, b.y, b.z);
    adopt(a, b, 16.5, v);
    CHECK(v.status == CN_AGENT_FOLLOWING && v.route_status == CN_SEARCH_PARTIAL_BUDGET);
    // Arriving at the end of the route drops it: no route, no status.
    for (int tick = 0; tick < 200 && v.status == CN_AGENT_FOLLOWING; ++tick) {
        b.yaw = out.yaw;
        if (out.apply & CN_APPLY_VELOCITY) {
            b.x += static_cast<double>(out.vx) * dt;
            b.z += static_cast<double>(out.vz) * dt;
        }
        cn_ground_agent_tick(a, st, nullptr, f.physics, &b, static_cast<float>(dt), &out, &v);
    }
    CHECK(v.status == CN_AGENT_ARRIVED && v.path_points == 0 && v.route_status == CN_ROUTE_NONE);
    cn_ground_agent_destroy(a);
    cn_steering_destroy(st);
}

void bad_input() {
    CHECK(cn_world_create(nullptr) == nullptr);
    cn_world_desc d{};
    CHECK(cn_world_create(&d) == nullptr);
    CHECK(cn_cell(nullptr, 0, 0, 0, nullptr) == CN_CELL_UNKNOWN);
    CHECK(cn_search_ground(nullptr, nullptr) == 0);
    cn_ground_agent_desc ad{};
    CHECK(cn_ground_agent_create(&ad, nullptr, 0, 0, 0) == nullptr);
    CHECK(cn_world_step(nullptr, 10) == CN_ERR_ARG);
}

void run_scenarios() {
    cells_come_from_the_physics_cache();
    ground_routes();
    water_costs_and_swimmers();
    air_routes();
    the_service_queues_refuses_and_releases();
    ground_agent_walks_a_route();
    ground_agent_jumps_and_gets_unstuck();
    a_world_swap_drops_the_pending_search();
    air_agent_flies_to_the_horizon();
    probes_and_steering();
    steering_on_its_own();
    flood_reaches_face_neighbours_breadth_first();
    a_full_block_stepper_never_hops();
    a_glider_holds_over_a_waypoint_below_it();
    reach_floods_the_ground_moves_cheapest_first();
    vertical_bound_finds_a_deep_goal();
    agent_view_reports_the_route_status();
    bad_input();
}

// ---- 64-bit coordinates (ABI 3) ------------------------------------------------------------------

constexpr int64_t kFar = int64_t{1} << 40;

// Node Y was 12 unsigned bits (0..4095): routes far below 0 and far above 4095 were out of range.
void y_is_signed_and_unbounded() {
    for (int64_t base : {int64_t{-5000}, int64_t{-1}, int64_t{5000}, int64_t{1} << 33, -(int64_t{1} << 33)}) {
        TestWorld tw;
        cp_world_desc d{};
        d.fill = fill;
        d.user = &tw;
        cp_world* physics = cp_world_create(&d);
        cp_box full{0, 0, 0, 1, 1, 1};
        cp_shape_define(physics, FULL, &full, 1, SOLID | PICK, 0);
        cn_world_desc nd{};
        nd.physics = physics;
        nd.solid_mask = SOLID;
        nd.min_y = CN_Y_UNBOUNDED_MIN;
        nd.max_y = CN_Y_UNBOUNDED_MAX;
        cn_world* nav = cn_world_create(&nd);
        CHECK(nav != nullptr);
        tw.floor(base, -2, 12, -2, 2, FULL);
        tw.set(5, base + 1, 0, FULL); // a step on the way
        cn_search_info info{};
        cn_ground_query q = ground_query(0.5, static_cast<double>(base + 1), 0.5, 10.5,
                                         static_cast<double>(base + 1), 0.5);
        auto pts = run(nav, cn_search_ground(nav, &q), info);
        CHECK(info.status == CN_SEARCH_FOUND);
        CHECK(info.points >= 3 && near(pts[1], static_cast<double>(base + 1))
              && near(pts[static_cast<size_t>(info.points - 1) * 3], 10.5));
        float top = 0.0f;
        CHECK(cn_cell(nav, 5, base + 1, 0, &top) == CN_CELL_SOLID && top == 1.0f);
        // A flood along a column of the floor crosses any y.
        cn_flood_query fq{0, base, 0, 4, 100, SOLID, 0, CN_Y_UNBOUNDED_MIN, CN_Y_UNBOUNDED_MAX};
        cn_flood_cell out[64];
        CHECK(cn_flood(physics, &fq, out, 64) > 1 && out[0].y == base);
        cn_world_destroy(nav);
        cp_world_destroy(physics);
    }
}

// Far from 0 WITHOUT rebasing (origin 0, positions ~2^40 as doubles): the float math runs relative
// to an anchor near the search, so routes, waypoints and agents work exactly as at 0.
void far_routes_without_rebasing() {
    TestWorld tw;
    const int64_t fx = kFar + 3, fy = -kFar, fz = -kFar - 9;
    for (int64_t x = -2; x <= 20; ++x)
        for (int64_t z = -4; z <= 4; ++z) tw.cells[{fx + x, fy, fz + z}] = {FULL, 0};
    for (int64_t z = -4; z <= 4; ++z) tw.cells[{fx + 5, fy + 1, fz + z}] = {SNOW1, 0}; // a layer at x 5
    cp_world_desc d{};
    d.fill = fill;
    d.user = &tw;
    cp_world* physics = cp_world_create(&d);
    cp_box full{0, 0, 0, 1, 1, 1};
    cp_box snow{0, 0, 0, 1, 0.125f, 1};
    cp_shape_define(physics, FULL, &full, 1, SOLID | PICK, 0);
    cp_shape_define(physics, SNOW1, &snow, 1, SOLID | PICK, CP_SHAPE_PARTIAL);
    cn_world_desc nd{};
    nd.physics = physics;
    nd.solid_mask = SOLID;
    nd.min_y = CN_Y_UNBOUNDED_MIN;
    nd.max_y = CN_Y_UNBOUNDED_MAX;
    cn_world* nav = cn_world_create(&nd);
    const double bx = static_cast<double>(fx), by = static_cast<double>(fy) + 1.0, bz = static_cast<double>(fz);
    cn_ground_query q = ground_query(bx + 0.5, by, bz + 0.5, bx + 5.5, by, bz + 0.5);
    cn_search_info info{};
    auto pts = run(nav, cn_search_ground(nav, &q), info);
    CHECK(info.status == CN_SEARCH_FOUND);
    // The waypoint on the layer: x + 0.5 and the layer's real height, to well under 1/1000.
    const size_t last = static_cast<size_t>(info.points - 1) * 3;
    CHECK(std::fabs(pts[last] - (bx + 5.5)) < 1e-3 && std::fabs(pts[last + 1] - (by + 0.125)) < 1e-3);
    CHECK(std::fabs(pts[last + 2] - (bz + 0.5)) < 1e-3);

    // An agent walks it.
    cn_ground_agent_desc ad = agent_desc();
    cn_steering_desc sd = steering_desc();
    cn_steering* st = cn_steering_create(&sd);
    cn_body b = body_at(bx + 0.5, by + 0.5, bz + 0.5);
    cn_ground_agent* a = cn_ground_agent_create(&ad, nullptr, b.x, b.y, b.z);
    cn_agent_view v{};
    cn_apply out{};
    cn_ground_agent_move_to(a, bx + 12.5, by, bz + 0.5, 1.0f, 1.0f, &v);
    int arrived = -1;
    for (int tick = 0; tick < 400 && arrived < 0; ++tick) {
        b.yaw = out.yaw;
        if (out.apply & CN_APPLY_VELOCITY) {
            b.x += static_cast<double>(out.vx) * 0.05;
            b.z += static_cast<double>(out.vz) * 0.05;
        }
        cn_world_step(nav, 1 << 30);
        cn_ground_agent_tick(a, st, nav, physics, &b, 0.05f, &out, &v);
        if (v.status == CN_AGENT_ARRIVED) arrived = tick;
    }
    CHECK(arrived > 0 && std::fabs(b.x - (bx + 11.5)) < 0.7);
    cn_ground_agent_destroy(a);
    cn_steering_destroy(st);
    cn_world_destroy(nav);
    cp_world_destroy(physics);
}

// A queued search and a finished route stay right when frame origins move under them.
void origin_moves_keep_searches_and_routes() {
    Fixture f;
    f.tw.floor(63, -2, 20, -4, 4, FULL);
    cn_ground_query q = ground_query(0.5, 64, 0.5, 10.5, 64, 0.5);
    cn_search_info info{};
    auto before = run(f.nav, cn_search_ground(f.nav, &q), info);
    CHECK(info.status == CN_SEARCH_FOUND && info.points == 2);
    // Queue, move the nav world's origin, step, read: same absolute route in the new frame.
    int64_t id = cn_search_ground(f.nav, &q);
    const int64_t d[3] = {4099, -70001, 12};
    CHECK(cn_world_set_origin(f.nav, d[0], d[1], d[2]) == CN_OK);
    int64_t o[3];
    CHECK(cn_world_get_origin(f.nav, o) == CN_OK && o[0] == d[0] && o[1] == d[1] && o[2] == d[2]);
    cn_world_step(f.nav, 1 << 30);
    CHECK(cn_search_poll(f.nav, id, &info) == 1 && info.status == CN_SEARCH_FOUND && info.points == 2);
    double after[6];
    CHECK(cn_search_points(f.nav, id, after, 2) == 2);
    for (int i = 0; i < 6; ++i) CHECK(after[i] == before[static_cast<size_t>(i)] - static_cast<double>(d[i % 3]));
    cn_search_release(f.nav, id);
    CHECK(cn_world_set_origin(f.nav, 0, 0, 0) == CN_OK);

    // An agent following a route moves its frame mid-walk: route, goal and body all shift, it keeps
    // walking and arrives at the same absolute place.
    cn_ground_agent_desc ad = agent_desc();
    cn_steering_desc sd = steering_desc();
    cn_steering* st = cn_steering_create(&sd);
    cn_body b = body_at(0.5, 64.5, 0.5);
    cn_ground_agent* a = cn_ground_agent_create(&ad, nullptr, b.x, b.y, b.z);
    cn_agent_view v{};
    cn_apply out{};
    cn_ground_agent_move_to(a, 8.5, 64.0, 0.5, 1.0f, 1.0f, &v);
    int64_t frame[3] = {0, 0, 0};
    int arrived = -1;
    for (int tick = 0; tick < 300 && arrived < 0; ++tick) {
        b.yaw = out.yaw;
        if (out.apply & CN_APPLY_VELOCITY) {
            b.x += static_cast<double>(out.vx) * 0.05;
            b.z += static_cast<double>(out.vz) * 0.05;
        }
        if (tick == 20) {
            CHECK(v.status == CN_AGENT_FOLLOWING);
            const double gx = v.goal_x;
            frame[0] = -kFar;
            frame[1] = 12345;
            frame[2] = 7;
            CHECK(cn_ground_agent_set_origin(a, frame[0], frame[1], frame[2]) == CN_OK);
            b.x -= static_cast<double>(frame[0]);
            b.y -= static_cast<double>(frame[1]);
            b.z -= static_cast<double>(frame[2]);
            cn_ground_agent_move_to(a, 8.5 - static_cast<double>(frame[0]), 64.0 - static_cast<double>(frame[1]),
                                    0.5 - static_cast<double>(frame[2]), 1.0f, 1.0f, &v);
            CHECK(v.goal_x == gx - static_cast<double>(frame[0]));
            double route[30];
            int32_t complete = 0;
            int32_t n = cn_ground_agent_path(a, route, 10, &complete);
            CHECK(n >= 2 && near(route[static_cast<size_t>(n - 1) * 3] + static_cast<double>(frame[0]), 7.5));
        }
        cn_world_step(f.nav, 1 << 30);
        cn_ground_agent_tick(a, st, f.nav, f.physics, &b, 0.05f, &out, &v);
        if (v.status == CN_AGENT_ARRIVED) arrived = tick;
    }
    CHECK(arrived > 20 && std::fabs(b.x + static_cast<double>(frame[0]) - 7.5) < 0.7);
    cn_ground_agent_destroy(a);
    cn_steering_destroy(st);
}

// Cardinal facing: ids are quarter turns of the -Z front; yaw = cn_steer_yaw_for of the step, in [0, 360).
void cardinal_facing() {
    const int32_t want[4][2] = {{0, -1}, {-1, 0}, {0, 1}, {1, 0}};
    for (int32_t f = 0; f < CN_FACING_COUNT; ++f) {
        int32_t dx = 9, dz = 9;
        CHECK(cn_facing_step(f, &dx, &dz) == CN_OK && dx == want[f][0] && dz == want[f][1]);
        CHECK(cn_facing_quarter_turns(f) == f);
        CHECK(cn_facing_of_quarter_turns(f) == f && cn_facing_of_quarter_turns(f + 4) == f &&
              cn_facing_of_quarter_turns(f - 8) == f);
        CHECK(cn_facing_opposite(cn_facing_opposite(f)) == f && cn_facing_opposite(f) != f);
        int32_t ox = 0, oz = 0;
        cn_facing_step(cn_facing_opposite(f), &ox, &oz);
        CHECK(ox == -dx && oz == -dz);
        const float yaw = cn_facing_yaw(f);
        CHECK(yaw == 90.0f * static_cast<float>(f));
        CHECK(near(std::fmod(cn_steer_yaw_for(static_cast<float>(dx), static_cast<float>(dz)), 360.0f), yaw));
        CHECK(cn_facing_from_look(static_cast<float>(dx), static_cast<float>(dz)) == f);
        // One quarter turn (rotateY +90: (x, z) -> (z, -x)) of this facing's step is the next facing's step.
        int32_t nx = 0, nz = 0;
        cn_facing_step(cn_facing_of_quarter_turns(f + 1), &nx, &nz);
        CHECK(nx == dz && nz == -dx);
    }
    CHECK(CN_FACING_NORTH == 0 && CN_FACING_WEST == 1 && CN_FACING_SOUTH == 2 && CN_FACING_EAST == 3);
    CHECK(cn_facing_of_quarter_turns(-1) == CN_FACING_EAST);
    int32_t dx = 7, dz = 7;
    CHECK(cn_facing_step(4, &dx, &dz) == CN_ERR_ARG && dx == 7 && dz == 7);
    CHECK(cn_facing_step(-1, &dx, &dz) == CN_ERR_ARG);
    CHECK(cn_facing_step(0, nullptr, &dz) == CN_ERR_ARG);
    CHECK(cn_facing_quarter_turns(4) == CN_ERR_ARG && cn_facing_opposite(-1) == CN_ERR_ARG);
    CHECK(std::isnan(cn_facing_yaw(4)));
    // Dominant axis; ties go to Z; (0, 0) is NORTH.
    CHECK(cn_facing_from_look(0.9f, 0.3f) == CN_FACING_EAST && cn_facing_from_look(-0.9f, 0.3f) == CN_FACING_WEST);
    CHECK(cn_facing_from_look(0.3f, 0.9f) == CN_FACING_SOUTH && cn_facing_from_look(0.3f, -0.9f) == CN_FACING_NORTH);
    CHECK(cn_facing_from_look(1.0f, 1.0f) == CN_FACING_SOUTH && cn_facing_from_look(0.0f, 0.0f) == CN_FACING_NORTH);
    // Camera yaw: front (cos, sin) -> 0 = +X east, 90 = +Z south, 180 west, 270 north.
    CHECK(cn_facing_from_camera_yaw(0.0f) == CN_FACING_EAST && cn_facing_from_camera_yaw(90.0f) == CN_FACING_SOUTH);
    CHECK(cn_facing_from_camera_yaw(180.0f) == CN_FACING_WEST && cn_facing_from_camera_yaw(270.0f) == CN_FACING_NORTH);
    CHECK(cn_facing_from_camera_yaw(-90.0f) == CN_FACING_NORTH && cn_facing_from_camera_yaw(30.0f) == CN_FACING_EAST);
}

} // namespace

int main() {
    CHECK(cn_abi_version() == CN_ABI_VERSION);
    run_scenarios();
    // Far from 0 on every axis (Y negative), every frame origin moved there. Offsets are multiples of
    // 4096 so the air cubes (and the float math's anchor grid) line up with the world as at 0.
    g_off[0] = kFar;
    g_off[1] = -kFar - 4096 * 3;
    g_off[2] = -kFar + 4096 * 7;
    run_scenarios();
    g_off[0] = -kFar * 5;
    g_off[1] = kFar * 2;
    g_off[2] = kFar * 3;
    run_scenarios();
    g_off[0] = g_off[1] = g_off[2] = 0;
    y_is_signed_and_unbounded();
    vertical_bound_is_admissible();
    far_routes_without_rebasing();
    origin_moves_keep_searches_and_routes();
    cardinal_facing();
    if (failures != 0) {
        std::fprintf(stderr, "nav_world: %d check(s) failed\n", failures);
        return 1;
    }
    std::printf("nav_world: ok\n");
    return 0;
}
