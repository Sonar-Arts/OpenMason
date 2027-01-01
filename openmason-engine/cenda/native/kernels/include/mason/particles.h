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
 * DOCUMENTS. An FX file goes from its bytes into an mfx_document, and that into systems, worlds and sprites. A host that edits
 * documents has libomformat's values instead, and hands effects and systems over as flat bytes: omformat/omfx_wire.hpp.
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
 *    thread. mfx_last_error is per thread. Documents, and mfx_sprites until it is in use, may be used anywhere.
 *  - int32_t functions return MFX_OK, or a documented non-negative value, or MFX_ERR_*; those that return a pointer NULL.
 *    mfx_last_error then says why.
 *  - An mfx_world goes before its mfx_system, or with it.
 */
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MFX_ABI_VERSION 2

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

/* An FX system with everything that is in its file. It never changes, so any number of systems and threads may use it; close
 * it when nothing opens it for more. What was compiled from it stays. */
typedef struct mfx_document mfx_document;
/* `file`: an .omfx; or, with `container`, a game's own file around one, which that JSON describes
 * (omformat/omfx_container.hpp); or a document as one JSON text (omfx.hpp, write_text). */
mfx_document* mfx_document_open(const uint8_t* file, int64_t size, const char* container);
/* One of the engine's own systems, or with `alone` one of its effects, playing by itself. */
mfx_document* mfx_document_preset(const char* name, int32_t alone);
void mfx_document_close(mfx_document* document);
/* The document as an .omfx, or in the container described. Sections and files the engine does not know are as they were. */
mfx_bytes* mfx_document_save(const mfx_document* document, const char* container);
/* As one JSON text, which mfx_document_open reads: without its pictures, sounds and what the engine does not know. */
mfx_bytes* mfx_document_text(const mfx_document* document);

typedef struct mfx_document_info {
    const char* id;
    const char* object_id; /* the game's id for it, from its container; "" without one */
    const char* author;
    int32_t effects, emitters, parameters, handlers, cues, sounds;
    int32_t endless; /* 1 = something in it emits until it is stopped */
    int32_t gpu;     /* 1 = it has effects for the GPU */
} mfx_document_info;
int32_t mfx_document_get(const mfx_document* document, mfx_document_info* out);

/* All texts are the document's. NULL or MFX_ERR_ARG for an index that is not there. */
const char* mfx_document_effect(const mfx_document* document, int32_t index);
/* The emitter's name, and the index of its effect in `effect`. */
const char* mfx_document_emitter(const mfx_document* document, int32_t index, int32_t* effect);
/* The sound a cue plays. */
const char* mfx_document_cue(const mfx_document* document, int32_t index);

enum { MFX_PARAMETER_NUMBER = 0, MFX_PARAMETER_VECTOR = 1, MFX_PARAMETER_COLOR = 2 };
typedef struct mfx_parameter {
    const char* name;
    float value[4]; /* what it is until it is set; a number is the first, colours are r g b a */
    int32_t type;
    int32_t reserved;
} mfx_parameter;
int32_t mfx_document_parameter(const mfx_document* document, int32_t index, mfx_parameter* out);

typedef struct mfx_handler {
    const char* custom;  /* the event a host raises, or NULL: a particle's */
    const char* forward; /* the event the host hears of, or NULL */
    const char* sound;   /* or NULL */
} mfx_handler;
int32_t mfx_document_handler(const mfx_document* document, int32_t index, mfx_handler* out);

typedef struct mfx_sound {
    const char* event;
    const char* file;     /* in the document, or NULL */
    const char* checksum; /* of that file, or NULL */
    const char* resource; /* the host's, or NULL */
    const uint8_t* data;  /* of `file`, or NULL */
    int64_t size;
    float volume, pitch_min, pitch_max;
    int32_t variation;
} mfx_sound;
int32_t mfx_document_sound(const mfx_document* document, int32_t index, mfx_sound* out);

/* For C++ hosts that change what is in a document, with libomformat, and play what they have (omformat/omfx_wire.hpp).
 * Whether an effect keeps the rules and can run: its graph is compiled for it. */
int32_t mfx_effect_check(const uint8_t* effect, int64_t size);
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
/* Every texture the document's effects show, out of the document; one that is there already keeps its layer. Returns how many
 * layers there are now. */
int32_t mfx_sprites_add_document(mfx_sprites* sprites, const mfx_document* document);
/* What went wrong while documents were added, a line each: pictures no document has or that cannot be read, different ones of the
 * same name (the first is used). "" for nothing. */
const char* mfx_sprites_problems(const mfx_sprites* sprites);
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
/* Compiles the effects of a document, once however often it is asked; returns the id of the first: the others follow it in the
 * document's order. */
int32_t mfx_system_compile_document(mfx_system* system, const mfx_document* document);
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
/* Compiles the document's system and its effects, once however often it is asked. */
int32_t mfx_world_compile_document(mfx_world* world, const mfx_document* document);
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
