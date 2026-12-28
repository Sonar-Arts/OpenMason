/* Mason particles (mfx_*, OpenMason #200): particle effects and FX systems - their documents, their simulation on the CPU
 * and the GPU, and how they are drawn. Consumed by Java via FFM (com.openmason.engine.rendering.particles) and by the
 * C++ editor.
 *
 * WHAT IS WHERE. An mfx_system is a pool of particles with a fixed budget: effects are compiled into it, bursts and
 * emitters spawn them, sub-emitters spawn more. An mfx_world plays FX systems (emitters on a timeline, parameters,
 * events, a light, sounds) on one mfx_system. An mfx_renderer draws an mfx_system, in one draw call for any mix of
 * effects, and simulates its GPU effects. mfx_sprites holds the textures. The model itself - what an effect or a system
 * is made of, .omfx files and their JSON - is libomformat's omformat/omfx.hpp.
 *
 * WIRE. Effects, systems and documents come and go as flat bytes: omformat/omfx_wire.hpp, which C++ hosts encode with.
 *
 * SAME SEED, SAME PARTICLES: seed, calls and steps decide every float, on the CPU. GPU effects draw their own random
 * numbers and match them statistically.
 *
 * A HOST'S FRAME
 *   for phase in MFX_PHASE_START .. MFX_PHASE_RETIRE: mfx_world_phase, then act on mfx_world_outputs
 *   mfx_renderer_prepare                     culls, sorts, uploads, steps the GPU's effects
 *   mfx_renderer_begin, own uniforms, mfx_renderer_end      a draw; before and after water with a split plane
 *
 * Contract notes:
 *  - Lives in libcenda_kernels with its OWN handshake (mfx_abi_version). GL 3.3 from cx_gl_load; GPU effects need 4.3.
 *  - Calls are per frame or per batch, never per particle: the collider is asked for many cells at once.
 *  - After warm-up a frame allocates nothing.
 *  - Threading: a system, its world and a renderer that draws it belong to one thread at a time; the renderer's is the GL
 *    thread. mfx_last_error is per thread. What reads and writes documents, and mfx_sprites until it is in use, may run
 *    anywhere.
 *  - int32_t functions return MFX_OK, or a documented non-negative value, or MFX_ERR_*; those that return a pointer NULL.
 *    mfx_last_error then says why.
 *  - An mfx_world goes before its mfx_system, or with it.
 */
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MFX_ABI_VERSION 1

enum {
    MFX_OK = 0,
    MFX_ERR_ARG = -1,     /* null, an id that is not there, bytes that are no such value */
    MFX_ERR_INVALID = -2, /* an effect, system or document that breaks a rule */
    MFX_ERR_FORMAT = -3,  /* a file or text that cannot be read */
    MFX_ERR_STATE = -4,   /* a released instance; a second world */
    MFX_ERR_GL = -5,
    MFX_ERR_MEMORY = -6,
    MFX_ERR_FULL = -7     /* the world plays as many instances as it may */
};

#define MFX_MAX_PARTICLES 1048576
#define MFX_MAX_INSTANCES 4194304

int32_t mfx_abi_version(void);
const char* mfx_last_error(void);
/* The MFX_ERR_* of the call that returned NULL last. */
int32_t mfx_last_code(void);

/* Bytes the library made; free them with mfx_bytes_free. */
typedef struct mfx_bytes mfx_bytes;
const uint8_t* mfx_bytes_data(const mfx_bytes* bytes);
int64_t mfx_bytes_size(const mfx_bytes* bytes);
void mfx_bytes_free(mfx_bytes* bytes);

/* ---- Documents ---------------------------------------------------------------------------------- */

/* The kinds of value mfx_check knows. */
enum {
    MFX_VALUE_RANGE = 0, MFX_VALUE_SIZE_KEY, MFX_VALUE_COLOR_KEY, MFX_VALUE_SUB_EMITTER, MFX_VALUE_ATTRIBUTE, MFX_VALUE_NODE,
    MFX_VALUE_MODULE, MFX_VALUE_GRAPH, MFX_VALUE_EFFECT, MFX_VALUE_EMITTER, MFX_VALUE_PARAMETER, MFX_VALUE_BINDING,
    MFX_VALUE_HANDLER, MFX_VALUE_LIGHT_KEY, MFX_VALUE_LIGHT, MFX_VALUE_CUE, MFX_VALUE_SYSTEM, MFX_VALUE_SPRITE,
    MFX_VALUE_DOCUMENT
};

/* Whether a value keeps the rules; an effect's graph is compiled for it. Of a document only the names of its files are
 * looked at, not its effects or any contents: writing it checks the rest. */
int32_t mfx_check(int32_t kind, const uint8_t* wire, int64_t size);

/* .omfx version 2: file bytes to a document and back. */
mfx_bytes* mfx_document_read(const uint8_t* file, int64_t size);
mfx_bytes* mfx_document_write(const uint8_t* document, int64_t size);
/* The document's system as JSON text to edit, and the document with an edited one. */
mfx_bytes* mfx_document_json(const uint8_t* document, int64_t size);
mfx_bytes* mfx_document_with_json(const uint8_t* document, int64_t size, const char* json, int64_t json_size);

/* .omfx version 1, a library of effects: a list of effects and back. `known`: a list of texts, the names sub-emitters may
 * use that are not in the file (NULL: none). */
mfx_bytes* mfx_effects_read(const char* json, int64_t json_size, const uint8_t* known, int64_t known_size);
mfx_bytes* mfx_effects_write(const uint8_t* effects, int64_t size);
mfx_bytes* mfx_effect_write(const uint8_t* effect, int64_t size);
mfx_bytes* mfx_graph_read(const char* json, int64_t json_size);
mfx_bytes* mfx_graph_write(const uint8_t* graph, int64_t size);

/* A version 1 library as documents (wire::Migration). Asked twice: with `images` NULL it only names what it needs, as a
 * list of effects (after an atlas's frames have become textures); then with `images`, a list of (texture, omfx::Image),
 * and `bursts`, one number an effect. `atlas` may be NULL. */
mfx_bytes* mfx_migrate(const char* json, int64_t json_size, const char* author, const uint8_t* atlas, int64_t atlas_size,
                       const uint8_t* images, int64_t images_size, const int32_t* bursts, int32_t burst_count);

/* A sprite as R G B A bytes, top row first (width * height * 4). */
mfx_bytes* mfx_sprite_decode(const uint8_t* sprite, int64_t size, int32_t* width, int32_t* height);

/* The engine's own: a list of effects, then a list of documents. */
mfx_bytes* mfx_presets(void);

/* ---- Sprites ------------------------------------------------------------------------------------ */

#define MFX_MAX_CELL 1024
/* Frame codes: a layer of the texture array, or one of these. */
#define MFX_FIRST_PROCEDURAL_FRAME 0xFFF0
#define MFX_FRAME_MISSING 0xFFFD
#define MFX_FRAME_SQUARE 0xFFFE
#define MFX_FRAME_SOFT_DISC 0xFFFF

typedef struct mfx_sprites mfx_sprites;

mfx_sprites* mfx_sprites_create(int32_t cell);
void mfx_sprites_destroy(mfx_sprites* sprites);
/* width * height colours 0xRRGGBBAA, straight alpha, top row first, scaled to the cell. Returns its layer. */
int32_t mfx_sprites_add(mfx_sprites* sprites, const char* name, int32_t width, int32_t height, const uint32_t* rgba);
int32_t mfx_sprites_layer(const mfx_sprites* sprites, const char* name); /* -1: not there */
int32_t mfx_sprites_count(const mfx_sprites* sprites);
/* Layer after layer: cell * cell * 4 bytes R G B A, premultiplied. */
const uint8_t* mfx_sprites_pixels(const mfx_sprites* sprites);
/* A mipmapped GL_TEXTURE_2D_ARRAY of the layers, the caller's to delete; 0 for no layers. */
int32_t mfx_sprites_upload(const mfx_sprites* sprites, uint32_t* texture);

/* ---- The particle system ------------------------------------------------------------------------ */

typedef struct mfx_system mfx_system;

mfx_system* mfx_system_create(int32_t capacity, uint64_t seed);
void mfx_system_destroy(mfx_system* system);

/* Compiles an effect; returns its id. `targets`: the ids of what its sub-emitters spawn, in their order. */
int32_t mfx_system_compile(mfx_system* system, const uint8_t* effect, int64_t size, const int32_t* targets, int32_t count);
/* Puts another effect in the place of `id`, at once and everywhere: live particles, emitters, FX systems, other effects'
 * sub-emitters. What particles rolled at birth stays. A target of -1 is the effect itself. */
int32_t mfx_system_replace(mfx_system* system, int32_t id, const uint8_t* effect, int64_t size, const int32_t* targets,
                           int32_t count);
int32_t mfx_system_effect_live(const mfx_system* system, int32_t id);
/* Which texture shows is looked up here; NULL: none (the checker of missing ones). It is shared, not copied. */
int32_t mfx_system_sprites(mfx_system* system, const mfx_sprites* sprites);

int32_t mfx_system_burst(mfx_system* system, int32_t effect, double x, double y, double z, int32_t count);
/* With a launch direction of its own and colours multiplied by `tint` (0xRRGGBBAA). */
int32_t mfx_system_burst_tinted(mfx_system* system, int32_t effect, double x, double y, double z, float dx, float dy, float dz,
                                int32_t count, uint32_t tint);
/* `dt` seconds, at most a quarter of one. A system with a world is stepped by that. */
int32_t mfx_system_update(mfx_system* system, float dt);
int32_t mfx_system_clear(mfx_system* system, int32_t emitters_too);

/* Positions are floats relative to the anchor: keep it near the camera. Particles stay where they are. */
int32_t mfx_system_anchor(mfx_system* system, double x, double y, double z);
/* Where effects thin out from (their lodDistance). */
int32_t mfx_system_viewer(mfx_system* system, double x, double y, double z);
int32_t mfx_system_no_viewer(mfx_system* system);
int32_t mfx_system_wind(mfx_system* system, float x, float y, float z);
int32_t mfx_system_seed(mfx_system* system, uint64_t seed);

/* What stops particles: how high the solid part of each unit cell is, 0 .. 1 from its bottom, for `count` cells whose
 * lowest corners are at x, y, z in the world. Called during a step, on its thread, at most three times a sub-step for 256
 * particles. */
typedef void (*mfx_collider)(void* user, const int32_t* x, const int32_t* y, const int32_t* z, int32_t count, float* heights);
int32_t mfx_system_collider(mfx_system* system, mfx_collider collider, void* user); /* NULL: nothing does */

/* GPU effects on the GPU (1) or the CPU (0, the start). They go back to the CPU by themselves when no renderer has stepped
 * them for 300 steps, or one without compute shaders prepares the system. */
int32_t mfx_system_gpu(mfx_system* system, int32_t on);
int32_t mfx_system_gpu_on(const mfx_system* system);

typedef struct mfx_system_info {
    int64_t spawned, dropped, lod_skipped, events_dropped;
    int64_t memory_bytes;
    int64_t gpu_requests_dropped, gpu_events_dropped;
    int32_t live, slots, emitters, effects;
    int32_t gpu_held;
    int32_t reserved;
} mfx_system_info;
int32_t mfx_system_get(const mfx_system* system, mfx_system_info* out);

/* The live particles' columns, `live` long: valid until the next call that changes the system. */
typedef struct mfx_particles {
    float* position[3]; /* relative to the anchor */
    float* velocity[3];
    float* age;
    float* inv_life;
    float* rotation;
    float* spin;
    float* size[2];
    uint32_t* tint;
    int32_t* effect;
    int32_t* owner;
    int32_t live;
    int32_t reserved;
} mfx_particles;
int32_t mfx_system_particles(mfx_system* system, mfx_particles* out);
/* The column of an attribute component of a graph ("heat", "swirl.x"), or NULL. */
const float* mfx_system_attribute(const mfx_system* system, const char* name);

/* An effect's programs as text (0 spawn, 1 update, 2 emitter), or NULL when it has none; what is compared for equality.
 * `lane_instructions` and `lane_registers` may be NULL. */
mfx_bytes* mfx_system_program(const mfx_system* system, int32_t effect, int32_t stage, int32_t* lane_instructions,
                              int32_t* lane_registers);
/* The GLSL of a kernel of an effect's GPU pool, or with effect -1 of the shared sort (mason/particle_gpu.h). */
mfx_bytes* mfx_system_kernel(const mfx_system* system, int32_t effect, const char* kernel);

/* ---- Emitters ----------------------------------------------------------------------------------- */

/* Returns its id, which is never used again. A call for one that is gone changes nothing. */
int32_t mfx_emitter_create(mfx_system* system, int32_t effect, double x, double y, double z);
int32_t mfx_emitter_remove(mfx_system* system, int32_t emitter);
int32_t mfx_emitter_position(mfx_system* system, int32_t emitter, double x, double y, double z);
int32_t mfx_emitter_direction(mfx_system* system, int32_t emitter, float x, float y, float z); /* 0 0 0: the effect's */
int32_t mfx_emitter_rate(mfx_system* system, int32_t emitter, float scale);
int32_t mfx_emitter_tint(mfx_system* system, int32_t emitter, uint32_t rgba);
int32_t mfx_emitter_duration(mfx_system* system, int32_t emitter, float seconds, int32_t then_remove);
int32_t mfx_emitter_active(mfx_system* system, int32_t emitter, int32_t active);
int32_t mfx_emitter_burst(mfx_system* system, int32_t emitter, int32_t count);
enum { MFX_EMITTER_GONE = 0, MFX_EMITTER_PAUSED = 1, MFX_EMITTER_ACTIVE = 2 };
int32_t mfx_emitter_state(mfx_system* system, int32_t emitter);

/* ---- The FX world ------------------------------------------------------------------------------- */

typedef struct mfx_world mfx_world;

/* One for a system (MFX_ERR_STATE). */
mfx_world* mfx_world_create(mfx_system* system, int32_t max_instances);
/* Its particles live on, nobody's. */
void mfx_world_destroy(mfx_world* world);

/* Returns the id to play it by. `effects`: the ids of its emitters' effects, in their order. */
int32_t mfx_world_compile(mfx_world* world, const uint8_t* fx, int64_t size, const int32_t* effects, int32_t count);
/* Returns the instance's slot, the host's until mfx_instance_release, or MFX_ERR_FULL. */
int32_t mfx_world_play(mfx_world* world, int32_t fx, double x, double y, double z);
int32_t mfx_world_stop_all(mfx_world* world, float fade);

enum {
    MFX_PHASE_START = 0,  /* cycles that are due: bursts and start cues */
    MFX_PHASE_STEP = 1,   /* the particle system, and what its events set off */
    MFX_PHASE_EMIT = 2,   /* emission over the frame, stops, the clock */
    MFX_PHASE_RETIRE = 3  /* released instances that are done go */
};
/* Runs a phase and returns how many outputs it left: what the host does in between counts for the phases after it. */
int32_t mfx_world_phase(mfx_world* world, int32_t phase, float dt);

enum { MFX_CUE = 0, MFX_EVENT = 1, MFX_EVENT_SOUND = 2 };
typedef struct mfx_output {
    double x, y, z;
    int32_t slot;
    int32_t kind;  /* a cue to play; a handler's event for the host; a handler's sound to play */
    int32_t index; /* the cue or the handler, in the system's order */
    float volume;
} mfx_output;
const mfx_output* mfx_world_outputs(const mfx_world* world);

typedef struct mfx_light {
    double x, y, z;
    int32_t slot;
    float r, g, b;
    float intensity;
    float radius;
} mfx_light;
/* The lights that are on; returns how many. The list is valid until the next call. */
int32_t mfx_world_lights(mfx_world* world, const mfx_light** out);

typedef struct mfx_world_info {
    int64_t events_dropped, events_handled, plays_refused;
    int32_t instances, pooled;
} mfx_world_info;
int32_t mfx_world_get(const mfx_world* world, mfx_world_info* out);

/* An instance whose slot went back to the pool is MFX_ERR_STATE. */
enum { MFX_INSTANCE_IN_USE = 1, MFX_INSTANCE_ALIVE = 2, MFX_INSTANCE_STOPPING = 4 };
typedef struct mfx_instance {
    double x, y, z;
    double time;
    int32_t live; /* its particles, and what they spawned */
    int32_t flags;
} mfx_instance;
int32_t mfx_instance_get(mfx_world* world, int32_t slot, mfx_instance* out);
int32_t mfx_instance_move(mfx_world* world, int32_t slot, double x, double y, double z);
/* Colours are r g b a, 0 .. 1; a number is x. */
int32_t mfx_instance_set(mfx_world* world, int32_t slot, int32_t parameter, float x, float y, float z, float w);
int32_t mfx_instance_value(mfx_world* world, int32_t slot, int32_t parameter, float out[4]);
/* Raises the custom event this handler listens to; its handlers run in the next step. */
int32_t mfx_instance_raise(mfx_world* world, int32_t slot, int32_t handler);
/* No more cycles; emission and light fade out over so many seconds. A second call can only shorten that. */
int32_t mfx_instance_stop(mfx_world* world, int32_t slot, float fade);
int32_t mfx_instance_release(mfx_world* world, int32_t slot);
/* Goes on as another system: clock, place and particles stay, emitters and parameters are matched by name. Returns 1 when
 * nothing plays the old one any more; its id is free then. */
int32_t mfx_instance_retarget(mfx_world* world, int32_t slot, int32_t fx);

/* ---- Drawing ------------------------------------------------------------------------------------ */

/* What the shaders read of a particle. */
#define MFX_RECORD_SIZE 32
#define MFX_FLAG_EMISSIVE 1
#define MFX_ORIENTATION_SHIFT 1

typedef struct mfx_frame {
    double origin[3];     /* of render space, in the world */
    float view[16];       /* column-major */
    float projection[16];
    float camera[3];      /* render space */
    float ambient;
    float fog_color[3];
    float fog_density;    /* 0 = none */
    float max_distance;   /* infinity = none */
    float split[4];       /* a x + b y + c z + d = 0 in render space, such as a water surface */
    int32_t splits;       /* 1 = draw what is beyond the plane apart from what is before it */
    uint32_t depth;       /* a copy of the scene's depth for soft particles, 0 = none */
    uint32_t sprites;     /* the texture of mfx_sprites_upload, 0 = none */
    int32_t reserved;
} mfx_frame;

/* The part without GL: which particles show, in what order, and their records. */
typedef struct mfx_batch mfx_batch;
mfx_batch* mfx_batch_create(void);
void mfx_batch_destroy(mfx_batch* batch);
int32_t mfx_batch_prepare(mfx_batch* batch, mfx_system* system, const mfx_frame* frame); /* how many show */
int32_t mfx_batch_pack(const mfx_batch* batch, void* records);
typedef struct mfx_batch_info {
    int64_t scratch_bytes;
    int32_t count;
    int32_t behind;        /* the first ones, beyond the split plane */
    int32_t sorted;
    int32_t reserved;
    const int32_t* order;  /* the particle of each record */
} mfx_batch_info;
int32_t mfx_batch_get(const mfx_batch* batch, mfx_batch_info* out);

/* The vertex shader with a host's functions in it: `hooks` is GLSL that defines particleLight and/or particleColor, the
 * engine's own stand in for the other. `vertex` NULL: only what goes in. */
enum { MFX_HOOK_LIGHT = 1, MFX_HOOK_COLOR = 2 };
mfx_bytes* mfx_vertex_source(const char* vertex, const char* hooks, int32_t flags);

typedef struct mfx_renderer mfx_renderer;
mfx_renderer* mfx_renderer_create(const char* vertex, const char* fragment);
void mfx_renderer_destroy(mfx_renderer* renderer);
/* The GL program, for a host's own uniforms. */
uint32_t mfx_renderer_program(const mfx_renderer* renderer);
/* Whether draws put back the GL state they change (the start). */
int32_t mfx_renderer_restores(mfx_renderer* renderer, int32_t restores);

/* Culls, sorts and uploads the system's particles and steps its GPU effects; returns how many CPU particles show. */
int32_t mfx_renderer_prepare(mfx_renderer* renderer, mfx_system* system, const mfx_frame* frame);
enum { MFX_DRAW_ALL = 0, MFX_DRAW_BEHIND = 1, MFX_DRAW_FRONT = 2 };
/* Starts a draw of what was prepared: 1 with the program bound, for the host's uniforms and mfx_renderer_end; 0 when there
 * is nothing to draw. `depth` replaces the frame's (a host may copy it only once there is something to draw). */
int32_t mfx_renderer_begin(mfx_renderer* renderer, int32_t part, uint32_t depth);
int32_t mfx_renderer_end(mfx_renderer* renderer); /* particles drawn */

typedef struct mfx_renderer_info {
    int64_t uploaded_bytes, fence_waits;
    int64_t ring_bytes; /* of the CPU particles' buffer */
    int64_t gpu_bytes;  /* of the GPU effects */
    int32_t segment_instances, reallocations;
    int32_t drawn, draw_calls; /* since the last prepare */
    int32_t gpu_alive, gpu_visible, gpu_pools; /* as last read back */
    int32_t gpu;        /* 1 = it runs GPU effects */
    int64_t gpu_spawns_dropped;
} mfx_renderer_info;
int32_t mfx_renderer_get(const mfx_renderer* renderer, mfx_renderer_info* out);
/* The batch of the last prepare, the renderer's own. */
const mfx_batch* mfx_renderer_batch(const mfx_renderer* renderer);

/* What GPU particles collide with; copied. Both need a renderer that runs GPU effects (MFX_ERR_STATE).
 * A box of cells with the height of each (h * 255), x fastest, then z, then y; outside is air. NULL heights: none. */
int32_t mfx_renderer_volume(mfx_renderer* renderer, int32_t x, int32_t y, int32_t z, int32_t size_x, int32_t size_y,
                            int32_t size_z, const uint8_t* heights);
/* Ground: the height of each `cell` wide square, row after row in z. Used without a volume. NULL heights: none. */
int32_t mfx_renderer_ground(mfx_renderer* renderer, double x, double z, float cell, int32_t width, int32_t depth,
                            const float* heights);
/* Event records an effect's GPU pool can write a frame, 0 without a pool. */
int32_t mfx_renderer_event_capacity(const mfx_renderer* renderer, int32_t effect);

#ifdef __cplusplus
}
#endif
