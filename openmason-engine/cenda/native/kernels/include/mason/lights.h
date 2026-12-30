/* Mason lights (mlt_*): the engine's dynamic light management (OpenMason #131), consumed by Java via
 * FFM (com.openmason.engine.rendering.lighting.MasonLights).
 *
 * Four parts, every value the HOST's data (the engine holds no light list, no palette, no reach):
 *
 *  1. SELECTION + THE LIGHT BLOCK. The host lists the candidate lights it knows (placed emitters,
 *     carried lights, lights it remembers in unloaded space) with a ranking position; mlt_select
 *     ranks them by distance to the eye and splits them into a NEAR tier (shadowed, bounce-lit,
 *     read by every lit shader) and a FAR tier (unshadowed, for distant terrain), with near slots
 *     reserved for lights the host always keeps (a light the viewer carries). The host resolves
 *     the selected candidates into lights (emission point, tint, flicker) and mlt_lights_publish
 *     packs them into ONE std140 uniform block (`MasonLights`, engine GLSL
 *     /shaders/lighting/point_lights.glsl), uploaded once a frame and shared by every program that
 *     includes the file: no light uniform is set per program or per draw.
 *
 *  2. POINT SHADOWS. Six 90-degree depth views per near light into a depth texture array (layer =
 *     slot * 6 + face). The terrain's depth is CACHED per light and only redrawn when the light
 *     moved or the set of terrain meshes within its reach changed (exact mesh identities, not a
 *     hash); moving casters are drawn every frame onto a fresh copy of the cached terrain (never
 *     accumulated). The engine plans the views (matrices, which terrain cubes each face sees,
 *     which casters each face sees, which lights refresh); the HOST issues the draws between
 *     mlt_pshadow_terrain / mlt_pshadow_casters calls, with its own shaders.
 *
 *  3. SUN CASCADES. When each cascade of the host's sun shadow map re-renders: staggered intervals,
 *     an early refresh when the viewer moved or turned past what the old fit covers, a full refresh
 *     after a pause or a jump of the key light (sun to moon), the fade near the horizon.
 *
 *  4. INDIRECT (BOUNCE) LIGHT. One small voxel irradiance volume per near light: directly lit
 *     solid faces seed the air beside them, a few attenuating steps carry that light round corners.
 *     Volumes are tiled in one R16F 3D texture (the atlas) sampled by point_lights.glsl. The engine
 *     decides when a volume is stale (the light moved a quarter block, or the host's world
 *     revision changed), the host classifies the cells (what blocks light is the host's rule), the
 *     engine rebuilds only volumes whose cells or source changed.
 *
 * Contract notes:
 *  - Lives in libcenda_kernels with its OWN handshake (mlt_abi_version).
 *  - GL: functions marked GL use the table cx_gl_load resolved (cenda/render.h) and fail with
 *    MLT_ERR_GL until it has; the rest runs without a context. Every GL function restores the GL
 *    state it changes except where documented (mlt_pshadow_begin .. _end bracket).
 *  - Threading: GL-free functions are reentrant on distinct objects. An object belongs to one
 *    thread (the render thread). mlt_last_error is per thread.
 *  - Arithmetic is IEEE single/double without contraction (the library builds with
 *    -ffp-contract=off); the formulas are spelled out where a host may need to reproduce them.
 *  - Errors: functions returning int32_t return MLT_OK (or a documented non-negative value) or a
 *    negative MLT_ERR_* code; mlt_last_error then describes the failure. Out-parameters are
 *    untouched on failure.
 */
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MLT_ABI_VERSION 4

enum {
    MLT_OK = 0,
    MLT_ERR_ARG = -1,   /* null pointer, a value outside its documented range, a non-finite value */
    MLT_ERR_STATE = -2, /* a call out of order (e.g. mlt_pshadow_terrain outside begin .. end) */
    MLT_ERR_GL = -3,    /* GL not loaded, or a GL object failed */
    MLT_ERR_ALLOC = -4  /* out of memory */
};

/* Capacities fixed by the engine GLSL (/shaders/lighting/point_lights.glsl, far_lights.glsl,
 * /shaders/shadow/point_shadow.glsl, indirect_light.glsl). */
#define MLT_MAX_NEAR 16
#define MLT_MAX_FAR 1008
/* The far lights' lookup grid: cells of 2 * radius, wrapped (toroidal), powers of two. */
#define MLT_FAR_GRID_X 16
#define MLT_FAR_GRID_Y 4
#define MLT_FAR_GRID_Z 16
#define MLT_FAR_GRID_CELLS 1024 /* X * Y * Z */
#define MLT_SHADOW_FACES 6
#define MLT_INDIRECT_SIZE 23 /* cells per volume edge; the light sits in cell 11 */
#define MLT_INDIRECT_GRID 4  /* volumes tiled 4 x 4 in x and y */
#define MLT_MAX_CASCADES 4

/* MLT_ABI_VERSION of the loaded library. */
int32_t mlt_abi_version(void);

/* Text of the last failure on THIS thread ("" if none). Valid until the next mlt_ call on it. */
const char* mlt_last_error(void);

/* =============================================================================================
 * 1. Selection and the light block
 * =========================================================================================== */

/* The flicker every light shares: an eased pulse, 0 at the loop's ends and 1 at its middle.
 *   t = elapsed / period;  t -= floor(t);
 *   tri = t < 0.5 ? 2t : 2 - 2t;   pulse = tri * tri * (3 - 2 tri)
 * and the intensity multiplier floor + (1 - floor) * pulse. period > 0. */
float mlt_light_pulse(float elapsed, float period);
float mlt_light_intensity(float elapsed, float period, float floor_);

typedef struct mlt_select_settings {
    int32_t near_capacity; /* 0 .. MLT_MAX_NEAR: near slots, reserved ones included */
    int32_t far_capacity;  /* 0 .. MLT_MAX_FAR */
    float local_reach;     /* > 0, blocks: a light farther than this is never near, and a
                              MLT_CANDIDATE_LOCAL candidate farther than it is dropped */
    int32_t reserved;      /* 0 */
} mlt_select_settings;

/* Settings that match nothing in particular: every near and far slot, reach 64. */
int32_t mlt_select_settings_default(mlt_select_settings* out);

enum {
    /* Only lit within local_reach (a light someone carries): dropped, not demoted, beyond it. */
    MLT_CANDIDATE_LOCAL = 1u
};

/* One light the host could use this frame (56 bytes). */
typedef struct mlt_candidate {
    double position[3]; /* world: ranked by d = (float)((dx*dx + dy*dy) + dz*dz), dx = x - eye x */
    int64_t tie[3];     /* among equal d: lower tie_class first, then lower tie[0], tie[1], tie[2] */
    int32_t tie_class;
    uint32_t flags;     /* MLT_CANDIDATE_* */
} mlt_candidate;

/* One selected candidate (16 bytes). */
typedef struct mlt_selection {
    int32_t candidate; /* index into the candidates passed */
    int32_t near;      /* 1 = near tier, 0 = far tier */
    float distance_sq; /* d, see mlt_candidate */
    int32_t reserved;
} mlt_selection;

/* Ranks the candidates and picks this frame's lights, nearest first.
 *
 * Candidates are sorted by (d, tie_class, tie[0], tie[1], tie[2]) ascending, stably (equal keys keep
 * the order passed); MLT_CANDIDATE_LOCAL ones with d > local_reach^2 are dropped first. With
 * near_limit = near_capacity - reserved_near, the first near_limit + far_capacity of them are kept,
 * and walking them in order: entry i is NEAR when i < near_limit and d <= local_reach^2, else FAR;
 * the walk stops at the first FAR entry met once far_capacity FAR entries are out. The selection is
 * written in that order (at most out_capacity entries; *out_count = how many).
 *
 * reserved_near: near slots the host fills itself, before the selected ones (0 .. near_capacity). */
int32_t mlt_select(const mlt_select_settings* settings, const double eye[3], int32_t reserved_near,
                   const mlt_candidate* candidates, int32_t count, mlt_selection* out,
                   int32_t out_capacity, int32_t* out_count);

/* One light to draw this frame (56 bytes). */
typedef struct mlt_light {
    double position[3]; /* world, the point it emits from */
    float color[3];     /* tint at full intensity */
    float peak;         /* radiance a surface right at the light receives */
    float period;       /* flicker loop, seconds, > 0 */
    float floor_;       /* intensity multiplier at the loop's dimmest, 0 .. 1 */
    float elapsed;      /* loop-elapsed time, seconds (the host adds its own phase) */
    int32_t far;        /* 0 = near tier, 1 = far tier */
} mlt_light;

/* The frame's shared values. */
typedef struct mlt_lights_frame {
    int64_t origin[3];    /* render origin: a light's render position is (float)(world - origin) */
    float radius;         /* > 0: every light's reach, blocks (also the shadow views' far plane) */
    float soft_cap;       /* > 0: the summed torchlight's ceiling, as a multiple of albedo */
    float night_ambient;  /* lights are fully on at or below this ambient level .. */
    float day_ambient;    /* .. and suppressed on sky-exposed surfaces at this one (> night) */
} mlt_lights_frame;

/* What publish made of each light passed (8 bytes). */
typedef struct mlt_published {
    int32_t slot; /* near slot (0 ..), the light's shadow and bounce slot; -1 = far or dropped */
    float pulse;  /* mlt_light_pulse(elapsed, period) */
} mlt_published;

/* The block, as the GLSL declares it (std140, 2558 vec4 = 40928 bytes):
 *   ivec4 header: x near count, y far count, z 1 = point shadows on, w 1 = bounce light on
 *   vec4  look:   x soft cap, y night ambient, z day ambient, w far grid cells per block = 1 / (2 radius)
 *   vec4  nearPos[16]:   xyz render position, w radius
 *   vec4  nearColor[16]: rgb color * peak * intensity, w slot
 *   vec4  farPos[1008]:   xyz render position, w radius
 *   vec4  farColor[1008]: rgb color * peak * intensity, w 0
 *   uvec4 farCells[256]:  one uint per grid cell, (first << 16) | count: its run in farIndex
 *   uvec4 farIndex[252]:  far light indices (one uint each), grouped by cell, ascending within one
 * Near lights fill nearPos/nearColor in the order passed (slot = their index); far ones farPos;
 * a near light past MLT_MAX_NEAR or a far one past MLT_MAX_FAR is dropped (slot -1). The header's z
 * and w come from `shadows` / `indirect`.
 *
 * The far grid lets a surface test only the far lights around it. A light is in ONE cell,
 *   c = floor(render position * look.w) per axis,  g = c & (MLT_FAR_GRID_* - 1),
 *   cell = g.x + MLT_FAR_GRID_X * (g.z + MLT_FAR_GRID_Z * g.y)
 * and since a cell is a light's diameter wide, those reaching a point p are all in the 2 x 2 x 2
 * cells from floor(p * look.w - 0.5): eight different cells of the wrapped grid, so none is met twice.
 * Lights a whole grid apart share a cell; the distance test sorts them out.
 *
 * The block is larger than the 16 KiB GL guarantees (every desktop driver has 64 KiB):
 * mlt_lights_create fails with MLT_ERR_GL where it does not fit. */
#define MLT_BLOCK_VEC4S 2558
#define MLT_BLOCK_FLOATS (MLT_BLOCK_VEC4S * 4)

/* GL-free: packs the block (int fields as their int32 bits) and fills `published` (count entries,
 * may be null). */
int32_t mlt_lights_pack(const mlt_lights_frame* frame, const mlt_light* lights, int32_t count,
                        int32_t shadows, int32_t indirect, float out[MLT_BLOCK_FLOATS],
                        mlt_published* published);

typedef struct mlt_lights mlt_lights;

/* GL. The block's buffer, bound to uniform-buffer binding point `binding` (0 .. 35; 0 is the
 * atmosphere's fog, so a host normally passes 1). Starts with no lights. */
mlt_lights* mlt_lights_create(int32_t binding);

/* GL. Packs and uploads this frame's lights (skipped when the bytes did not change), keeps the
 * current shadows / indirect flags, binds the buffer to the binding point. */
int32_t mlt_lights_publish(mlt_lights* lights, const mlt_lights_frame* frame, const mlt_light* list,
                           int32_t count, mlt_published* published);

/* GL. Sets the header's shadow / bounce flags (0 or 1) of the published block and uploads them.
 * They persist across publishes until set again. */
int32_t mlt_lights_set_flags(mlt_lights* lights, int32_t shadows, int32_t indirect);

/* GL. Binds the binding point to the frame's block (none = 0) or to an empty block: no lights, no
 * shadows, no bounce (none = 1), for draws outside the world (a UI preview of a model). */
int32_t mlt_lights_bind(mlt_lights* lights, int32_t none);

/* GL. Points `program`'s MasonLights block at this object's binding point and its samplers
 * (u_pointShadowMap, u_pointIndirectMap; a sampler the program lacks is skipped) at the given
 * texture units. Once per program; the current program is restored. */
int32_t mlt_lights_attach(const mlt_lights* lights, uint32_t program, int32_t shadow_unit,
                          int32_t indirect_unit);

uint32_t mlt_lights_buffer(const mlt_lights* lights);
int64_t mlt_lights_uploads(const mlt_lights* lights);
/* The last published block (MLT_BLOCK_FLOATS floats), for tests. */
int32_t mlt_lights_block(const mlt_lights* lights, float out[MLT_BLOCK_FLOATS]);
void mlt_lights_destroy(mlt_lights* lights);

/* =============================================================================================
 * 2. Point shadows
 * =========================================================================================== */

typedef struct mlt_pshadow_settings {
    int32_t capacity;     /* 1 .. MLT_MAX_NEAR: lights with a shadow slot */
    int32_t resolution;   /* 16 .. 4096: each face's size, texels */
    float radius;         /* > near_plane: far plane = the lights' reach */
    float near_plane;     /* > 0 (0.05 = point_shadow.glsl's) */
    float cube_edge;      /* > 0: edge of a terrain cube, blocks */
    float offset_factor;  /* polygon offset while drawing depth */
    float offset_units;
    int32_t reserved;     /* 0 */
} mlt_pshadow_settings;

int32_t mlt_pshadow_settings_default(mlt_pshadow_settings* out);

/* One terrain mesh the host could draw into a light's depth (32 bytes). */
typedef struct mlt_pshadow_cube {
    uint64_t identity; /* changes whenever the mesh does (a remesh = a new identity) */
    int64_t min[3];    /* world block of its min corner; the cube spans cube_edge from it */
} mlt_pshadow_cube;

/* One moving caster (32 bytes): a bounding sphere in world space. */
typedef struct mlt_pshadow_caster {
    double center[3];
    float radius;
    int32_t reserved;
} mlt_pshadow_caster;

/* One face's view, as planned (valid until the next mlt_pshadow_plan). */
typedef struct mlt_pshadow_view {
    float view[16];            /* column-major, render space; = lookAt(light, light + axis, up) */
    float projection[16];      /* perspective(90 deg, 1, near_plane, radius), GL depth range */
    float view_projection[16]; /* projection * view */
    int32_t refresh;           /* 1 = the terrain layer is redrawn this frame */
    int32_t layer;             /* slot * 6 + face */
    const int32_t* cubes;      /* when refresh: indices into the cubes passed that this face sees */
    int32_t cube_count;
    int32_t caster_count;
    const int32_t* casters;    /* indices into the casters passed that this face sees */
} mlt_pshadow_view;

typedef struct mlt_pshadow mlt_pshadow;

/* GL-free until mlt_pshadow_begin. */
mlt_pshadow* mlt_pshadow_create(const mlt_pshadow_settings* settings);

/* A new resolution reallocates the arrays at the next begin; any change forgets every cache. */
int32_t mlt_pshadow_set_settings(mlt_pshadow* shadows, const mlt_pshadow_settings* settings);

/* GL-free. Plans the frame for `count` lights (0 .. capacity) at the given RENDER positions
 * (render = world - origin), against this frame's drawable terrain cubes and moving casters.
 *
 * Faces are +X, -X, +Y, -Y, +Z, -Z, looking from the light along the axis with up (0,-1,0),
 * (0,-1,0), (0,0,1), (0,0,-1), (0,-1,0), (0,-1,0). A cube is NEAR a light when the light's
 * squared distance to its box (render space: (float)(min - origin) .. + cube_edge) is below
 * radius^2; a face sees a near cube whose box passes the frustum test of its view_projection,
 * and a caster whose sphere is within radius of the light and passes the same test (sphere).
 * A light REFRESHES when its slot holds no cached terrain, it moved (any component), or its
 * near cubes' identities differ, in order, from the cached ones. Slots >= count are forgotten. */
int32_t mlt_pshadow_plan(mlt_pshadow* shadows, const int64_t origin[3], const float* positions,
                         int32_t count, const mlt_pshadow_cube* cubes, int32_t cube_count,
                         const mlt_pshadow_caster* casters, int32_t caster_count);

/* GL-free. The planned view of `light` (0 .. count-1), `face` (0 .. 5). */
int32_t mlt_pshadow_view_of(const mlt_pshadow* shadows, int32_t light, int32_t face,
                            mlt_pshadow_view* out);

/* GL-free. Records the plan's refreshed lights as cached (what _end does); for tests without GL. */
int32_t mlt_pshadow_commit(mlt_pshadow* shadows);

/* GL. Opens the pass: saves the GL state it will change (framebuffer bindings, viewport, program,
 * vertex array, active texture, depth test/func/mask, blend, cull face, polygon offset), allocates
 * the two depth arrays (cached terrain, live) when needed, and sets depth state: test on, LESS,
 * writes on, no blend, no culling (both sides cast), polygon offset fill. What the host's draws bind
 * until _end (buffers, textures) is theirs to put back. */
int32_t mlt_pshadow_begin(mlt_pshadow* shadows);

/* GL. Binds and clears the CACHED terrain layer of (light, face), viewport = resolution. The host
 * then draws the face's planned cubes. Only for a refreshing light. */
int32_t mlt_pshadow_terrain(mlt_pshadow* shadows, int32_t light, int32_t face);

/* GL. Copies the cached terrain layer of (light, face) into the LIVE array and binds the live
 * layer; the host then draws the face's casters. Every planned face, every frame, takes either this
 * or mlt_pshadow_no_casters. */
int32_t mlt_pshadow_casters(mlt_pshadow* shadows, int32_t light, int32_t face);

/* GL. Says that nothing moving casts into (light, face) this frame: its live layer is the terrain
 * alone, copied only when it is not that already (ABI 2). A torch in an empty room costs nothing. */
int32_t mlt_pshadow_no_casters(mlt_pshadow* shadows, int32_t light, int32_t face);

/* GL. Closes the pass: commits the cache, restores the saved state, binds the live array on
 * texture unit `unit` (the active texture is restored). */
int32_t mlt_pshadow_end(mlt_pshadow* shadows, int32_t unit);

/* GL. Binds the live array on `unit` (no-op when none was drawn yet). */
int32_t mlt_pshadow_bind(const mlt_pshadow* shadows, int32_t unit);

/* Forgets every cached terrain layer (a new world, a pause in the pass). */
void mlt_pshadow_invalidate(mlt_pshadow* shadows);

/* Terrain layers redrawn since create (tests, profiling). */
int64_t mlt_pshadow_refreshes(const mlt_pshadow* shadows);

/* Live layers copied from the cached terrain since create (tests, profiling). */
int64_t mlt_pshadow_copies(const mlt_pshadow* shadows);
void mlt_pshadow_destroy(mlt_pshadow* shadows);

/* =============================================================================================
 * 3. Sun cascades
 * =========================================================================================== */

typedef struct mlt_sun_settings {
    int32_t cascades;                    /* 1 .. MLT_MAX_CASCADES */
    int32_t interval[MLT_MAX_CASCADES];  /* >= 1: frames between scheduled updates */
    int32_t phase[MLT_MAX_CASCADES];     /* 0 .. interval-1: the frame (mod interval) it updates on */
    float stale_move_fraction;           /* >= 0: an anchor move past radius * this refreshes early */
    float stale_move_min;                /* >= 0: .. but never below this many blocks */
    float stale_turn_dot;                /* -1 .. 1: a forward dot below this refreshes early */
    float fade_start;                    /* key light elevation (y of its direction) where shadows end */
    float fade_range;                    /* > 0: elevation span they fade in over */
    float key_jump_dot;                  /* -1 .. 1: a key-direction dot below this = a jump */
    int32_t reserved;                    /* 0 */
} mlt_sun_settings;

/* 3 cascades every 1 / 2 / 4 frames on phases 0 / 1 / 2, move 0.05 of the radius (>= 1 block),
 * turn 0.999, fade from 0.02 over 0.10, jump below 0.99. */
int32_t mlt_sun_settings_default(mlt_sun_settings* out);

typedef struct mlt_sun_frame {
    int32_t enabled;          /* 0 = the pass is off this frame */
    int32_t settings_changed; /* 1 = the host's shadow quality or distance changed */
    float key_direction[3];   /* toward the key light (any length > 0) */
    float forward[3];         /* the viewer's look direction (unit) */
    double anchor[3];         /* the viewer's position, world */
    float radius[MLT_MAX_CASCADES]; /* each cascade's current bounding radius (last fit) */
} mlt_sun_frame;

typedef struct mlt_sun_plan {
    int32_t active;                    /* 1 = draw the pass this frame */
    float fade;                        /* 0 .. 1: shadow strength multiplier from the elevation */
    int32_t update[MLT_MAX_CASCADES];  /* 1 = re-render this cascade */
    int32_t full;                      /* 1 = every cascade refreshes (first frame, pause, jump) */
} mlt_sun_plan;

typedef struct mlt_sun mlt_sun;

mlt_sun* mlt_sun_create(const mlt_sun_settings* settings);

/* Decides this frame. When inactive (disabled, or fade <= 0) the next active frame is a full
 * refresh. When active, the updated cascades' anchor and forward are recorded and the frame
 * counter advances. fade = clamp((key.y - fade_start) / fade_range, 0, 1) on the key direction
 * as passed; the jump test compares the last NORMALIZED key direction with the one passed:
 * dot < key_jump_dot * |key|. Scheduled: full, or frame % interval == phase; early: |anchor -
 * last anchor| > max(stale_move_min, radius * stale_move_fraction) or dot(last forward, forward)
 * < stale_turn_dot. */
int32_t mlt_sun_schedule(mlt_sun* sun, const mlt_sun_frame* frame, mlt_sun_plan* out);

/* What the cascades cover this frame. Matrices are column-major floats. */
typedef struct mlt_sun_cover {
    float view[16];           /* rigid: render space (world minus `origin`) to view space, looking along -Z */
    float projection[16];     /* perspective; the field of view and the aspect ratio are read from it */
    int64_t origin[3];        /* the frame's render origin, blocks */
    float split_far[MLT_MAX_CASCADES]; /* ascending view distances where the cascades end */
    float near_distance;      /* > 0, below split_far[0]: where the first one starts */
    float caster_backup;      /* >= 0: how much nearer to the light a volume starts, for casters out of view */
    int32_t resolution;       /* >= 1: texels along one side of the map */
    int32_t reserved;         /* 0 */
} mlt_sun_cover;              /* 184 bytes */

typedef struct mlt_cascade {
    float light_view_proj[16]; /* render space of `origin` to light clip space (z -1 .. 1) */
    float center[3];           /* the bounding sphere of its slice of the view, render space */
    float radius;
    float split_far;           /* as it was when the cascade was fitted, so it matches the drawn map */
    float texel;               /* blocks one texel of the map covers */
    int32_t reserved[2];
} mlt_cascade;                 /* 96 bytes */

/* Fits the cascades mlt_sun_schedule called due (since the last fit) to the view, light coming from its key direction, and
 * expresses every other one, which keeps its volume and its drawn map, against this frame's origin. out: `cascades` entries.
 * A volume is an orthographic box around the bounding sphere of a slice of the view, so its size does not change as the
 * viewer turns; it moves in whole texels of a lattice fixed to the WORLD, exact at any int64 origin, so shadow edges do
 * not crawl as the viewer moves or the origin steps. MLT_ERR_STATE before the first active frame. */
int32_t mlt_sun_fit(mlt_sun* sun, const mlt_sun_cover* cover, mlt_cascade* out);

/* The next active frame refreshes every cascade (the scene was suspended). */
void mlt_sun_invalidate(mlt_sun* sun);
void mlt_sun_destroy(mlt_sun* sun);

/* =============================================================================================
 * 4. Indirect (bounce) light
 * =========================================================================================== */

/* A cell of a volume, as the host classifies it. */
enum {
    MLT_CELL_OPEN = 0,    /* light passes */
    MLT_CELL_SOLID = 1,   /* blocks light and reflects it (a lit face seeds the air beside it) */
    MLT_CELL_UNKNOWN = 2  /* blocks light, reflects none (unloaded space) */
};

/* The model's constants: seed = REFLECTANCE * falloff^2 * cosine / max(dist, 0.001) at each air
 * cell beside a lit solid face (strongest face wins), then SPREAD_STEPS steps where every air
 * cell takes max(itself, neighbour * STEP_TRANSMISSION) over its six neighbours. */
#define MLT_INDIRECT_REFLECTANCE 0.22f
#define MLT_INDIRECT_STEP_TRANSMISSION 0.55f
#define MLT_INDIRECT_SPREAD_STEPS 4

/* GL-free: one volume's radiance. size >= 3; cells[(z * size + y) * size + x] (MLT_CELL_*);
 * source in volume-local cells (a source inside a solid or outside lights nothing); out gets
 * size^3 floats, x fastest. */
int32_t mlt_indirect_rebuild(int32_t size, const uint8_t* cells, const float source[3], float radius,
                             float* out);

typedef struct mlt_indirect mlt_indirect;

/* GL-free until the first upload. capacity 1 .. MLT_INDIRECT_GRID^2. */
mlt_indirect* mlt_indirect_create(int32_t capacity);

/* Slots >= count are forgotten (the next light there starts fresh). */
int32_t mlt_indirect_retain(mlt_indirect* indirect, int32_t count);

/* Whether slot's volume must be re-read for a light at world `source` (float, blocks) given the
 * host's world `revision` (any value that changes whenever a cell may have): returns 1 and the
 * volume's world origin (floor(source) - 11 per axis) when the source moved to another quarter
 * block cell (floor(source * 4)) or the revision changed, else 0. A 1 must be followed by
 * mlt_indirect_submit for the same slot. */
int32_t mlt_indirect_check(mlt_indirect* indirect, int32_t slot, const float source[3], int64_t revision,
                           int32_t origin[3]);

/* GL-free. The cells of the volume mlt_indirect_check asked for (cells[(z * 23 + y) * 23 + x],
 * MLT_CELL_*). Rebuilds the slot when its source moved or a cell changed (returns 1; the atlas
 * takes it at the next mlt_indirect_bind), else keeps it (returns 0). The source used is the
 * centre of its quarter-block cell. */
int32_t mlt_indirect_submit(mlt_indirect* indirect, int32_t slot, const uint8_t* cells, float radius);

/* GL. Uploads the volumes rebuilt since the last call, then binds the atlas (a 3D R16F texture,
 * 92 x 92 x 23) on texture unit `unit`; the active texture is restored. MLT_ERR_STATE before
 * any volume was built. */
int32_t mlt_indirect_bind(mlt_indirect* indirect, int32_t unit);

/* GL-free: the slot's last radiance (23^3 floats, x fastest); MLT_ERR_STATE if none. */
int32_t mlt_indirect_volume(const mlt_indirect* indirect, int32_t slot, float* out);

/* Forgets every slot (a new world); the atlas is kept. */
void mlt_indirect_reset(mlt_indirect* indirect);
/* Volumes rebuilt since create (tests, profiling). */
int64_t mlt_indirect_rebuilds(const mlt_indirect* indirect);
void mlt_indirect_destroy(mlt_indirect* indirect);

#ifdef __cplusplus
}
#endif
