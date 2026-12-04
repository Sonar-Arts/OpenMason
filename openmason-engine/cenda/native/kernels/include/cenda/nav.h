/* Cenda navigation — Wayfind route search, the search service and the agents that walk and fly the
 * routes, behind a C ABI, consumed by Java via FFM (com.openmason.engine.nav.CendaNav / NavWorld /
 * GroundAgent / AirAgent / NavProbes). OpenMason #116 (#89 G2c).
 *
 * THE WORLD AS NAVIGATION SEES IT is the physics cache (physics.h): a cn_world is created over a
 * cp_world and reads the same cell shapes and fluids bodies collide with, so a route and the body
 * walking it cannot disagree about a block. Each cell is classified once per search:
 *  - UNKNOWN: outside [min_y, max_y), or in a region the host reported not loaded (never cached by
 *    physics, so the next search asks again). Impassable to walkers; flyers may allow it.
 *  - SOLID: its shape is in solid_mask; its TOP is cp_cell_top over the whole cell (a full block 1,
 *    a snow layer or stair tread its real height).
 *  - HAZARD: its shape is in hazard_mask. Impassable.
 *  - LIQUID: its fluid is in fluid_mask; its top is the fluid's surface height.
 *  - otherwise OPEN.
 * Tops are quantised to 1/1024 of a cell per search.
 *
 * SEARCHES are A* (ties broken by f, then h, then discovery order: the same query always gives the
 * same route) over one of two domains:
 *  - GROUND: a node is the cell a walker's feet occupy; each cell has one canonical standing surface
 *    (a partial solid is stood on in its own cell, the cell above it is not standable; water is
 *    stood in at its waterline); eight horizontal moves, each landing flat, else up to the first
 *    standable cell within the climb limit, else down within the fall limit; diagonals need both
 *    flanking columns clear; water costs a wade/swim multiplier; a rise above max_step_up costs
 *    jump_cost, a smaller one step_cost, a drop fall_cost_per_block per block. The route is the
 *    collinear-collapsed node chain, as waypoints at cell centres at the feet's resting height.
 *  - AIR: a node is a cube of cell_size blocks, flyable when every cell in it is open (unknown
 *    cells make it UNKNOWN: passable at unknown_cost when allowed); 26 moves, diagonals need the
 *    face-neighbours they brush; costs: length, climb/descend surcharge, altitude_cost per cell away
 *    from cruise_y. The route is string-pulled through known-flyable cells, waypoints at cube centres.
 * Unreachable goals return the chain to the node nearest the goal (partial) — a walker should still
 * walk as close as it can.
 *
 * THE SERVICE: searches are queued (cn_search_*, and the agents' own) and run by cn_world_step on the
 * owner thread, a bounded number of expansions per step; a queue holding max_in_flight searches
 * refuses more (load sheds: the asker retries after its own back-off). Results wait for their asker.
 *
 * AGENTS carry one body each along routes:
 *  - a GROUND AGENT is told where to go (move_to, cheap to repeat every tick) and each tick it
 *    throttles searches, adopts results (dropping one whose goal has since drifted), follows the
 *    waypoints, steers (turns toward the heading at a capped rate, sets horizontal velocity, hops an
 *    obstacle in the way, strokes over a shore from water), jumps where the route planned a rise the
 *    step cannot make, notices being wedged and replans. It never moves the body itself: the tick
 *    returns what to apply (yaw, horizontal velocity, a jump or a swim stroke) and the host applies it.
 *  - an AIR AGENT routes to a horizon plan_range along the bearing to a far destination, re-planned
 *    as the flyer advances, and publishes the point to fly at; it does not steer.
 * Every number that tunes them (radii, back-offs, cooldowns, limits, speeds) comes from the host's
 * descriptor.
 *
 * THREADING: a cn_world, its agents' ticks and commands, and the probes run on the owner thread of
 * the cp_world they read. cn_stats_get may be called from any thread. Destroy the cn_world before its
 * cp_world.
 *
 * COORDINATES (ABI 3, OpenMason #142): cells are int64 and ABSOLUTE everywhere (cn_cell, world and
 * air-profile Y bounds, reach cells, flood cells); Y is signed and unbounded (CN_Y_UNBOUNDED_*).
 * Positions are doubles relative to a FRAME ORIGIN, and every object that takes positions has its
 * own (default 0): a cn_world's (cn_world_set_origin: raw search queries, their waypoints, reach
 * surfaces), an agent's (cn_*_agent_set_origin: bodies, goals, routes, steer targets, views), and
 * a probe's or cn_steering_steer's is its cp_world's (cp_set_origin). A host normally keeps them all
 * equal. Results are stored against absolute cells, so moving an origin never invalidates a queued
 * search, a finished result or a route. Searches do their float math (surfaces, costs, waypoints)
 * relative to an anchor on a 4096-block grid near their start: the retired Java Wayfind's arithmetic
 * exactly within 2048 blocks of the frame origin, full precision at any distance.
 */
#pragma once

#include <stdint.h>

#include "cenda/physics.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 4 (2026-12-03): cn_limits.flags (was reserved; CN_LIMITS_VERTICAL_BOUND) and
 * cn_agent_view.route_status (was reserved, always 0 = CN_SEARCH_FOUND to an old reader). Sizes and
 * offsets unchanged; flags 0 = ABI 3's searches exactly. */
/* 5 (2026-12-04): cn_steering_desc.model_yaw_offset removed (44 -> 40 bytes: collide_mask @32,
 * step_height @36) and cn_steer_yaw_for takes no offset. Every model faces -Z (Open Mason's one
 * model-facing standard): the yaw toward (dx, dz) is degrees(atan2(dx, dz)) + 180, exactly ABI 4's
 * value with offset 180. */
#define CN_ABI_VERSION 5

typedef struct cn_world cn_world;
typedef struct cn_steering cn_steering;
typedef struct cn_ground_agent cn_ground_agent;
typedef struct cn_air_agent cn_air_agent;

/* Results. */
enum {
    CN_OK = 0,
    CN_ERR_ARG = -1  /* null world/agent, bad sizes, non-finite input */
};

/* Unbounded Y range sentinels (cn_world_desc, cn_air_profile, cn_flood_query). */
#define CN_Y_UNBOUNDED_MIN INT64_MIN
#define CN_Y_UNBOUNDED_MAX INT64_MAX

/* Cell flags (cn_cell). OPEN is 0. */
#define CN_CELL_UNKNOWN 1u
#define CN_CELL_SOLID 2u
#define CN_CELL_LIQUID 4u
#define CN_CELL_HAZARD 8u

/* Search outcomes. */
enum {
    CN_SEARCH_FOUND = 0,               /* reached the goal */
    CN_SEARCH_PARTIAL_BUDGET = 1,      /* ran out of expansions: chain to the best node so far */
    CN_SEARCH_PARTIAL_UNREACHABLE = 2, /* explored everything reachable: chain to the best node */
    CN_SEARCH_NO_PATH = 3,             /* nothing beat the start (boxed in), or no standable start */
    CN_SEARCH_CANCELLED = 4,
    CN_SEARCH_OUT_OF_RANGE = 5         /* start or goal beyond +-2^62: not searched */
};

/* cn_limits.flags (ABI 4). Unknown bits are refused (CN_ERR_ARG / a refused search or agent).
 * CN_LIMITS_VERTICAL_BOUND: GROUND searches take the larger of the octile (x/z) distance and an
 *   admissible lower bound on the cost of the height still to cover (see nav_search.cpp,
 *   GroundDomain::vertical_bound), so a goal mostly straight above or below the start (a cave under
 *   the walker, a camp down a shaft) no longer floods the level it starts on. Routes stay optimal at
 *   heuristic_weight 1 and within heuristic_weight of optimal above it; they may differ from the
 *   flag-off search among equal-cost alternatives, and so may the expansion count. AIR searches
 *   ignore it. */
#define CN_LIMITS_VERTICAL_BOUND 1u
#define CN_LIMITS_KNOWN_FLAGS CN_LIMITS_VERTICAL_BOUND

/* Bounds on one search (16 bytes). */
typedef struct cn_limits {
    int32_t max_expansions;  /* > 0 */
    float max_cost;          /* > 0; FLT_MAX for none */
    float heuristic_weight;  /* >= 1 */
    int32_t flags;           /* CN_LIMITS_*; 0 = the ABI 3 search exactly (was reserved) */
} cn_limits;

/* How a walker moves (48 bytes). */
typedef struct cn_ground_profile {
    float height;              /* standing height: headroom every cell must give */
    int32_t column_radius;     /* extra columns of clearance either side */
    float max_step_up;         /* rise walked without a jump */
    float max_climb;           /* greatest rise on land, jumping included */
    float water_escape_climb;  /* greatest rise leaving water */
    float max_fall;            /* greatest voluntary drop */
    int32_t can_swim;          /* may enter water deeper than its feet */
    float wade_cost;           /* cost multiplier, water it stands in (>= 1) */
    float swim_cost;           /* cost multiplier, water over water (>= 1) */
    float step_cost;           /* surcharge for a step up */
    float jump_cost;           /* surcharge for a jump up */
    float fall_cost_per_block; /* surcharge per block dropped */
} cn_ground_profile;

/* How a flyer routes (48 bytes). */
typedef struct cn_air_profile {
    int32_t cell_size;     /* blocks per node edge; also the route's clearance */
    float altitude_cost;   /* per cell away from cruise_y */
    float climb_cost;      /* per cell of ascent */
    float descend_cost;    /* per cell of descent */
    int32_t allow_unknown; /* route through unloaded cells */
    float unknown_cost;    /* surcharge for entering one */
    double cruise_y;       /* frame y the route prefers (ABI 3: double, relative to the frame origin) */
    int64_t min_y;         /* lowest ABSOLUTE y a route may occupy (CN_Y_UNBOUNDED_MIN: none) */
    int64_t max_y;         /* highest (CN_Y_UNBOUNDED_MAX: none) */
} cn_air_profile;

typedef struct cn_world_desc { /* 40 bytes */
    cp_world* physics;
    uint32_t solid_mask;    /* shape categories that occupy space */
    uint32_t hazard_mask;   /* shape categories that are impassable hazards (0 = none) */
    uint32_t fluid_mask;    /* fluid categories that are liquid */
    int32_t max_in_flight;  /* queued searches before refusing; <= 0 picks 64 */
    int64_t min_y;          /* absolute; cells below are UNKNOWN (CN_Y_UNBOUNDED_MIN: none) */
    int64_t max_y;          /* absolute; cells at or above are UNKNOWN (CN_Y_UNBOUNDED_MAX: none) */
} cn_world_desc;

int32_t cn_abi_version(void);
/* The calling thread's last error message ("" when none). */
const char* cn_last_error(void);

cn_world* cn_world_create(const cn_world_desc* desc);
/* Drops every queued search and result. */
void cn_world_destroy(cn_world* world);

/* The frame of raw search queries, their waypoints and reach surfaces (default 0). Queued searches
 * and finished results stay valid: waypoints are read out in the frame current at that time. */
int32_t cn_world_set_origin(cn_world* world, int64_t ox, int64_t oy, int64_t oz);
int32_t cn_world_get_origin(const cn_world* world, int64_t* out);

/* The (absolute) cell's flags (CN_CELL_*); *out_top (may be NULL) receives its quantised top (0 when
 * OPEN or UNKNOWN). */
uint32_t cn_cell(cn_world* world, int64_t x, int64_t y, int64_t z, float* out_top);

/* Runs queued searches in submission order until expansion_budget expansions have been spent this
 * step (a search always runs to its own limit once started). Returns how many ran. */
int32_t cn_world_step(cn_world* world, int32_t expansion_budget);

/* Service counters (56 bytes). Any thread. */
typedef struct cn_stats {
    int64_t submitted;    /* searches queued */
    int64_t rejected;     /* refused (queue full) */
    int64_t completed;    /* searches run */
    int64_t failed;       /* searches that failed inside */
    int64_t partial;      /* completed with a partial chain */
    int64_t search_nanos; /* time spent searching */
    int32_t in_flight;    /* queued now */
    int32_t reserved;
} cn_stats;
void cn_stats_get(const cn_world* world, cn_stats* out);

/* ---- raw searches --------------------------------------------------------------------------- */
typedef struct cn_ground_query { /* 128 bytes */
    double feet[3];        /* the walker's FEET, in the world's frame (cell = floor(x), floor(y + 0.001), floor(z)) */
    double goal[3];        /* cell = floor(x), floor(y + 0.001), floor(z) */
    float goal_radius;     /* arrival distance in cells (0 = the exact cell) */
    int32_t snap_down;     /* start/goal are snapped onto a standable cell this far down ... */
    int32_t snap_up;       /* ... and up */
    int32_t reserved;      /* 0 */
    cn_ground_profile profile;
    cn_limits limits;
} cn_ground_query;

typedef struct cn_air_query { /* 120 bytes */
    double from[3];          /* the flyer's position, in the world's frame (cell = floor) */
    double goal[3];
    float goal_radius;       /* in blocks */
    int32_t goal_snap_cells; /* the goal is nudged onto flyable air within this many cells */
    cn_air_profile profile;
    cn_limits limits;
} cn_air_query;

typedef struct cn_search_info { /* 24 bytes */
    int32_t status;      /* CN_SEARCH_* */
    int32_t points;      /* waypoints in the route */
    int32_t complete;    /* the route reaches the goal */
    int32_t expansions;
    float cost;
    int32_t reserved;
} cn_search_info;

/* Queue a search. Returns its id (> 0), or 0 when the queue is full. A query out of range
 * resolves at once (CN_SEARCH_OUT_OF_RANGE). */
int64_t cn_search_ground(cn_world* world, const cn_ground_query* query);
int64_t cn_search_air(cn_world* world, const cn_air_query* query);
/* 1 when done (info filled), 0 while queued, CN_ERR_ARG for an unknown id. */
int32_t cn_search_poll(cn_world* world, int64_t id, cn_search_info* info);
/* Copies up to cap waypoints (xyz, in the world's current frame) of a finished search; returns its
 * waypoint count. */
int32_t cn_search_points(cn_world* world, int64_t id, double* xyz, int32_t cap);
/* Cancels a queued search or forgets a result. */
void cn_search_release(cn_world* world, int64_t id);

/* ---- agents -------------------------------------------------------------------------------- */
/* Agent status. */
enum {
    CN_AGENT_IDLE = 0,      /* no destination */
    CN_AGENT_SEARCHING = 1, /* a destination, no route yet */
    CN_AGENT_FOLLOWING = 2, /* walking / flying a route */
    CN_AGENT_ARRIVED = 3,   /* ground: reached the end of the route */
    CN_AGENT_NO_PATH = 4,   /* no route there (ground: for now; air: flying the bearing) */
    CN_AGENT_STUCK = 5      /* ground: wedged, replanning */
};

/* Body flags (in). */
#define CN_BODY_ON_GROUND 1u
#define CN_BODY_IN_WATER 2u
#define CN_BODY_GLIDING 4u  /* floats down slowly: over a waypoint well below it, the agent holds and
                               lets it sink rather than overshooting (ABI 2) */

/* A ground body as it stands this tick (64 bytes). */
typedef struct cn_body {
    double x, y, z;            /* origin (the top of the legs), in the caller's frame (ABI 3: double) */
    float yaw;                 /* degrees */
    float leg_height;          /* feet = y - leg_height */
    float half_width;          /* half the body's x extent (obstacle reach) */
    float half_length;         /* half its z extent */
    float move_speed;          /* base speed */
    float speed_multiplier;    /* the body's own multiplier (status effects) */
    float water_speed_factor;  /* speed factor while in water */
    float swim_stroke_reach;   /* how high a swim stroke carries it */
    uint32_t flags;            /* CN_BODY_* */
    uint32_t reserved;         /* 0 */
} cn_body;

/* What to apply to the body, in this order: yaw, jump/stroke, horizontal velocity (24 bytes). */
#define CN_APPLY_YAW 1u
#define CN_APPLY_VELOCITY 2u   /* set horizontal velocity to (vx, vz) */
#define CN_APPLY_JUMP 4u       /* jump (it was standing) */
#define CN_APPLY_SWIM_UP 8u    /* a swim stroke (it was in water) */
typedef struct cn_apply {
    uint32_t apply;
    float yaw;
    float vx, vz;
    uint32_t reserved[2];
} cn_apply;

/* cn_agent_view.route_status when the agent holds no route. */
#define CN_ROUTE_NONE (-1)

/* An agent's state after a call (48 bytes). path_version changes whenever the route changes. */
typedef struct cn_agent_view {
    int32_t status;       /* CN_AGENT_* */
    int32_t cursor;       /* waypoint being walked / flown toward */
    int32_t has_goal;
    int32_t path_version;
    double goal_x, goal_y, goal_z; /* the destination (when has_goal), in the agent's frame */
    int32_t path_points;
    int32_t route_status; /* ABI 4 (was reserved): the CN_SEARCH_* of the search that produced the
                             route the agent holds (CN_SEARCH_FOUND, or PARTIAL_BUDGET /
                             PARTIAL_UNREACHABLE for a partial chain it walks as far as it goes);
                             CN_ROUTE_NONE while it holds none */
} cn_agent_view;

/* Steering: how a body turns, hops and strokes. Its state (jump cooldown, hop boost) lives
 * in a cn_steering, shared by the ground agent that steers along routes and by host code that steers
 * the body directly (fleeing straight away, paddling at a bank). */
typedef struct cn_steering_desc { /* 40 bytes; the body's model faces -Z (ABI 5: no yaw offset) */
    float rotation_speed;          /* degrees per second */
    float hop_boost_speed;         /* horizontal speed mid-hop (<= 0: no boost) */
    float hop_duration;            /* hop boost safety cap, seconds (ends on landing) */
    float jump_cooldown;
    float swim_stroke_cooldown;
    float obstacle_look_ahead;     /* probe gap past the leading edge */
    float foot_probe_lift;         /* probe height above the feet */
    int32_t max_shore_probe_cells; /* how far up a shore is measured */
    uint32_t collide_mask;         /* shape categories the obstacle probe treats as solid */
    float step_height;             /* the body's own auto-step: at a full block or more, an obstacle
                                      one block high is stepped, never hopped (ABI 2) */
} cn_steering_desc;

typedef struct cn_ground_agent_desc { /* 112 bytes */
    cn_ground_profile profile;
    cn_limits limits;
    int32_t snap_down, snap_up;    /* the search's start/goal snapping */
    float repath_interval;         /* min seconds between searches */
    float no_path_retry;           /* back-off after a search found nothing */
    float saturated_retry;         /* back-off when the queue refused */
    float goal_drift;              /* goal movement that invalidates a route */
    float waypoint_radius;         /* horizontal distance that passes a waypoint */
    float waypoint_vertical_slack; /* vertical slack when passing one */
    float stuck_speed;             /* below this (blocks/s) a following body is not moving */
    float stuck_seconds;           /* that long and it is wedged */
    float jump_rise_margin;        /* jump where the next waypoint rises above max_step_up + this */
    float jump_approach;           /* ... within this horizontal distance of it */
} cn_ground_agent_desc;

typedef struct cn_air_agent_desc { /* 104 bytes */
    cn_air_profile profile;   /* cruise_y is the agent's cruise altitude, set per agent */
    cn_limits limits;
    float plan_range;         /* how far ahead one search plans */
    float replan_travel;      /* distance flown before re-planning */
    float replan_interval;    /* min seconds between searches */
    float no_path_retry;
    float saturated_retry;
    float waypoint_radius;    /* distance that passes a waypoint */
    float goal_radius;        /* the search's arrival radius, in blocks */
    int32_t goal_snap_cells;  /* the search's goal nudge */
    int32_t reserved[2];      /* 0 */
} cn_air_agent_desc;

/* Ground agents. Every position an agent call takes or returns is in the agent's frame: origin
 * (absolute xyz; NULL = 0) at creation, moved by cn_ground_agent_set_origin. The body position seeds
 * the stuck detector. */
cn_ground_agent* cn_ground_agent_create(const cn_ground_agent_desc* desc, const int64_t* origin, double x, double y,
                                        double z);
/* Frees the agent (a search it still had queued is dropped when its world next steps or expires). */
void cn_ground_agent_destroy(cn_ground_agent* agent);
/* Moves the agent's frame origin: its stored goal, route and stuck anchor are shifted by old - new,
 * and later calls take and give positions in the new frame. (ABI 3) */
int32_t cn_ground_agent_set_origin(cn_ground_agent* agent, int64_t ox, int64_t oy, int64_t oz);
/* Sets where to go; cheap to repeat every tick. goal_radius: arrival distance; speed: multiplier on
 * the body's speed while walking this route. */
int32_t cn_ground_agent_move_to(cn_ground_agent* agent, double x, double y, double z, float goal_radius,
                                float speed, cn_agent_view* view);
/* Abandons the destination and the route (the world may be NULL); writes a stop to out. */
int32_t cn_ground_agent_stop(cn_ground_agent* agent, cn_world* world, cn_apply* out, cn_agent_view* view);
/* Drops the route, keeps the destination, searches again at once. */
int32_t cn_ground_agent_replan(cn_ground_agent* agent, cn_world* world, cn_agent_view* view);
/* One tick: steering's own tick (cooldowns), then the route. steering: the body's (required); world:
 * the service (NULL when there is none); physics: for the obstacle probe (NULL: no probe). out: what
 * to apply to the body. */
int32_t cn_ground_agent_tick(cn_ground_agent* agent, cn_steering* steering, cn_world* world, cp_world* physics,
                             const cn_body* body, float dt, cn_apply* out, cn_agent_view* view);
/* Copies up to cap waypoints (xyz) of the current route; returns its waypoint count. */
int32_t cn_ground_agent_path(const cn_ground_agent* agent, double* xyz, int32_t cap, int32_t* out_complete);

/* Air agents. cruise starts at y. Positions in the agent's frame (origin at creation, NULL = 0;
 * cn_air_agent_set_origin). */
cn_air_agent* cn_air_agent_create(const cn_air_agent_desc* desc, const int64_t* origin, double x, double y,
                                  double z);
void cn_air_agent_destroy(cn_air_agent* agent);
/* As cn_ground_agent_set_origin (destination, cruise, route and plan origin shift). (ABI 3) */
int32_t cn_air_agent_set_origin(cn_air_agent* agent, int64_t ox, int64_t oy, int64_t oz);
void cn_air_agent_set_cruise(cn_air_agent* agent, double cruise_y);
int32_t cn_air_agent_move_to(cn_air_agent* agent, double x, double y, double z, cn_agent_view* view);
int32_t cn_air_agent_stop(cn_air_agent* agent, cn_world* world, cn_agent_view* view);
int32_t cn_air_agent_replan(cn_air_agent* agent, cn_world* world, cn_agent_view* view);
/* One tick at the flyer's position. */
int32_t cn_air_agent_tick(cn_air_agent* agent, cn_world* world, double x, double y, double z, float dt,
                          cn_agent_view* view);
/* The point to fly at from (x, y, z): the next waypoint, or the horizon while there is no route. */
int32_t cn_air_agent_steer_target(const cn_air_agent* agent, double x, double y, double z, double* out_xyz);
int32_t cn_air_agent_path(const cn_air_agent* agent, double* xyz, int32_t cap, int32_t* out_complete);

/* ---- steering ---------------------------------------------------------------------------------- */
cn_steering* cn_steering_create(const cn_steering_desc* desc);
void cn_steering_destroy(cn_steering* steering);
/* Advances the cooldowns; the hop boost ends when the body stands. Call once per tick before steering
 * (cn_ground_agent_tick does). */
int32_t cn_steering_tick(cn_steering* steering, int32_t on_ground, float dt);
/* One tick of steering along the normalised horizontal heading (dir_x, dir_z): turn toward it at the
 * rotation speed, hop an obstacle in the way (allow_jump; from water: stroke over a shore a stroke
 * can top), and set horizontal velocity = heading * (hop boost while hopping, else move_speed *
 * speed_multiplier * the body's own multiplier, times the water factor in water). physics may be
 * NULL (no probe). The body is in the physics world's frame. */
int32_t cn_steering_steer(cn_steering* steering, cp_world* physics, const cn_body* body, float dir_x, float dir_z,
                          float speed_multiplier, float dt, int32_t allow_jump, cn_apply* out);
/* Gets the body upward: a swim stroke in water, a jump when standing, sharing one cooldown. Returns 1
 * when it pushed (out says which), 0 when not. */
int32_t cn_steering_request_jump(cn_steering* steering, const cn_body* body, cn_apply* out);

/* Pure helpers. */
/* The yaw (degrees, JOML rotateY) that turns a model's front (-Z, the Open Mason standard) onto the
 * horizontal direction (dir_x, dir_z): degrees(atan2(dir_x, dir_z)) + 180, not wrapped. */
float cn_steer_yaw_for(float dir_x, float dir_z);
/* yaw turned toward target along the shortest arc by at most max_step degrees. */
float cn_steer_turn(float yaw, float target_yaw, float max_step);
/* Degrees left to turn from yaw to target along the shortest arc (>= 0). */
float cn_steer_yaw_error(float yaw, float target_yaw);

/* ---- cardinal facing (2026-12-04, added to CN ABI 5 without a bump) ------------------------------ *
 * The way a model's FRONT points, on the four horizontal axes: THE engine table every host (block
 * facing, mob spawns, placement) uses, Java mirror com.openmason.engine.model.Facing (pinned against
 * these exports by FacingNativeParityTest). Every model is authored with its front on -Z (right +X,
 * up +Y), so an unturned model faces NORTH, and a facing's id IS the number of JOML rotateY quarter
 * turns (+90 degrees each; one turn takes -Z to -X) that bring the authored front round to it:
 *   NORTH 0 (0, -1)   WEST 1 (-1, 0)   SOUTH 2 (0, +1)   EAST 3 (+1, 0)      (id, world step (dx, dz))
 * Its yaw is 90 * id degrees = cn_steer_yaw_for(dx, dz) reduced to [0, 360): the same model-yaw rule
 * as steering. North = -Z, south = +Z, east = +X, west = -X (the voxel world's face names). */
enum {
    CN_FACING_NORTH = 0,
    CN_FACING_WEST = 1,
    CN_FACING_SOUTH = 2,
    CN_FACING_EAST = 3
};
#define CN_FACING_COUNT 4
/* The world step facing points along: *out_dx, *out_dz each -1, 0 or 1. CN_ERR_ARG for a facing
 * outside 0..3 or a null out pointer (nothing written). */
int32_t cn_facing_step(int32_t facing, int32_t* out_dx, int32_t* out_dz);
/* Quarter turns (rotateY, +90 degrees each) from the authored -Z front onto facing (= its id), or
 * CN_ERR_ARG for a facing outside 0..3. */
int32_t cn_facing_quarter_turns(int32_t facing);
/* The facing of a model turned quarter_turns quarter turns from its authored front: any integer,
 * reduced floor-mod 4 (-1 = EAST). */
int32_t cn_facing_of_quarter_turns(int32_t quarter_turns);
/* The facing a half turn away, or CN_ERR_ARG for a facing outside 0..3. */
int32_t cn_facing_opposite(int32_t facing);
/* The model yaw (degrees, JOML rotateY) of a model facing that way: 90 * quarter turns, in [0, 360).
 * NaN for a facing outside 0..3. */
float cn_facing_yaw(int32_t facing);
/* The facing a horizontal look vector (dx, dz) points at, by its dominant axis: |dx| > |dz| -> EAST
 * when dx > 0 else WEST; otherwise SOUTH when dz > 0 else NORTH (a tie goes to the Z axis; (0, 0)
 * and NaN read as NORTH). */
int32_t cn_facing_from_look(float dx, float dz);
/* The facing of a viewer with this camera yaw (degrees) in the first-person camera convention
 * (engine-modeling FirstPersonCameraController, Stonebreak's camera): horizontal front = (cos yaw,
 * sin yaw) on (x, z), so 0 = +X (EAST), 90 = +Z (SOUTH). = cn_facing_from_look((float) cos(r),
 * (float) sin(r)) with r = yaw * 0.017453292519943295 in double (Java Math.toRadians). */
int32_t cn_facing_from_camera_yaw(float yaw_degrees);

/* ---- probes over the physics cache ------------------------------------------------------------ *
 * A cell BLOCKS when its shape is in mask and its top over the whole cell is a full block. Unloaded
 * cells read as the physics world's unloaded shape. Positions in, heights out, are in the physics
 * world's frame. Owner thread. */
/* Top of the first blocking cell with a non-blocking cell above it, scanning down from
 * floor(start_y) + scan_up to floor(start_y) - scan_down in the column at (x, z): that cell's y + 1.
 * -INFINITY when none. */
double cn_probe_ground_level(cp_world* physics, double x, double z, double start_y, int32_t scan_up,
                             int32_t scan_down, uint32_t mask);
/* y + 1 of the highest cell holding a fluid in fluid_mask from floor(y) + scan_up down to
 * floor(y) - scan_down in the column at (x, z); -INFINITY when none. */
double cn_probe_fluid_top(cp_world* physics, double x, double y, double z, int32_t scan_up, int32_t scan_down,
                          uint32_t fluid_mask);
/* 1 when no blocking cell touches the cube of half extent radius around (x, y, z). */
int32_t cn_probe_clear(cp_world* physics, double x, double y, double z, float radius, uint32_t mask);
/* y + 1 of the highest blocking cell within range of floor(from_y) in the column; -INFINITY when none. */
double cn_probe_column_peak(cp_world* physics, double x, double z, double from_y, int32_t range, uint32_t mask);

/* ---- reach ------------------------------------------------------------------------------------- *
 * Every cell a walker can reach, by the same moves a ground search makes: from the start (snapped
 * like a ground search's start), cheapest first (ties: discovery order), within radius columns of it
 * (Chebyshev, horizontal), at most max_cells of them, none costing more than max_cost. The host
 * applies its own goal ("any cell under open sky", "is this site reachable") to the result. Owner
 * thread of the world's physics. (ABI 2) */
typedef struct cn_reach_query { /* 96 bytes */
    double feet[3];        /* the walker's feet, in the world's frame (cell = floor(x), floor(y + 0.001), floor(z)) */
    int32_t snap_down;     /* the start snaps onto a standable cell this far down ... */
    int32_t snap_up;       /* ... and up */
    int32_t radius;        /* columns either side of the start that may be entered */
    int32_t max_cells;     /* cells expanded (> 0) */
    float max_cost;        /* FLT_MAX for none */
    int32_t reserved;      /* 0 */
    cn_ground_profile profile;
} cn_reach_query;

typedef struct cn_reach_cell { /* 40 bytes */
    int64_t x, y, z;       /* the ABSOLUTE cell the walker's feet occupy */
    int32_t parent;        /* index of the cell it was reached from (-1 for the start) */
    float cost;            /* route cost from the start */
    double surface;        /* frame y the feet rest at (the world's frame) */
} cn_reach_cell;

/* Writes the reached cells in the order they were settled (cheapest first) to out, the first cap of
 * them; returns how many were settled (0 when the start has nowhere to stand, CN_ERR_ARG on a bad
 * query). A parent always comes before its children. */
int32_t cn_reach_ground(cn_world* world, const cn_reach_query* query, cn_reach_cell* out, int32_t cap);

/* ---- flood ------------------------------------------------------------------------------------ *
 * A bounded breadth-first flood over the six face neighbours, for reachability questions that are not
 * routes ("which leaves can still reach a log"): from the start cell (always expanded, whatever it
 * holds), a neighbour is entered when its y is in [min_y, max_y), its shape's category intersects
 * pass_mask, and it is at most max_steps steps from the start. Cells expand in breadth-first order
 * (by distance, then discovery; neighbours in the order +x, -x, +y, -y, +z, -z), at most max_cells of
 * them. Owner thread of the physics world. */
typedef struct cn_flood_query { /* 56 bytes */
    int64_t x, y, z;     /* start cell (absolute) */
    int32_t max_steps;   /* farthest distance entered (>= 0) */
    int32_t max_cells;   /* expansion cap (> 0) */
    uint32_t pass_mask;  /* shape categories that can be entered */
    int32_t reserved;    /* 0 */
    int64_t min_y;       /* absolute; cells outside [min_y, max_y) are never entered (CN_Y_UNBOUNDED_*) */
    int64_t max_y;
} cn_flood_query;

typedef struct cn_flood_cell { /* 32 bytes */
    int64_t x, y, z;     /* absolute */
    uint32_t category;   /* the cell's shape category word, 0 when it holds none */
    uint32_t reserved;
} cn_flood_cell;

/* Writes the expanded cells in expansion order, the first cap of them; returns how many expanded
 * (CN_ERR_ARG on a bad query). */
int32_t cn_flood(cp_world* physics, const cn_flood_query* query, cn_flood_cell* out, int32_t cap);

#ifdef __cplusplus
}
#endif
