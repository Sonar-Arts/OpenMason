/* Mason shadow passes (msd_*, OpenMason #192): the depth of a sun shadow map and of point-light shadows, drawn by the
 * engine - terrain and moving casters - straight from the engine's plans. Consumed by Java via FFM
 * (com.openmason.engine.voxel.terrain.ShadowPass).
 *
 * The HOST says what casts: casters as bounding spheres, and for the ones a view sees the posed models they are drawn
 * with. It keeps the schedule and the cascade fit (mlt_sun_*, mason/lights.h), the light list and the quality values.
 * The engine culls the casters, uploads every pose once however many views show it, draws casters of the same model
 * together, and owns the programs, the sun map and the GL state.
 *
 * A frame:
 *   msd_casters_clear, msd_casters_add ..                              what may cast
 *   msd_sun_plan,   msd_casters_wanted, msd_casters_model .., msd_sun_draw
 *   msd_point_plan, msd_casters_wanted, msd_casters_model .., msd_point_draw
 * Posing is the expensive part of a caster, so it is asked for only once a view sees it: msd_casters_wanted names
 * each caster once a frame, and its models serve both passes.
 *
 * Models are GPU buffers the host uploaded: a vertex array with positions (attribute 0, vec3), skin ranges
 * (attribute 2, uvec2: first influence, count) and morph ranges (attribute 3, uvec2: first record, count), an element
 * buffer of uint32, a RG16UI buffer texture of influences (joint, weight / 65535) and one of RGBA32F morph records
 * (dx, dy, dz, target). A vertex is morphed, blended by its joints, then moved by the model's base matrix.
 *
 * GL state. Both draws restore framebuffers, viewport, program, vertex array, active texture, depth, blending,
 * culling and polygon offset, and the block unit's texture and sampler. They leave no buffer texture on the quad unit
 * and the four model units, and no generic buffer bound. The state guard (mason/gl_state.h) checks it.
 *
 * Contract notes:
 *  - Lives in libcenda_kernels with its OWN handshake (msd_abi_version). GL 3.3 from cx_gl_load.
 *  - Planning and the casters need no GL. One thread, the GL thread, for a pass and what it draws.
 *  - Matrices are column-major. Render space = world - origin (int64 blocks).
 *  - int32_t functions return MSD_OK (or a documented non-negative value) or MSD_ERR_*; msd_last_error then says why.
 */
#pragma once

#include <stdint.h>

#include "mason/lights.h"
#include "mason/terrain.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MSD_ABI_VERSION 1

enum { MSD_OK = 0, MSD_ERR_ARG = -1, MSD_ERR_STATE = -2, MSD_ERR_GL = -3, MSD_ERR_MEMORY = -4 };

int32_t msd_abi_version(void);
const char* msd_last_error(void);

typedef struct msd_pass msd_pass;

typedef struct msd_desc {
    int32_t block_unit; /* texture unit the block texture array is drawn from */
    int32_t quad_unit;  /* the terrain context's (mtr_context_create) */
    int32_t model_unit; /* the first of 4 units for the casters' buffer textures */
    int32_t reserved;   /* 0 */
} msd_desc;

msd_pass* msd_create(const msd_desc* desc);
void msd_destroy(msd_pass* pass);

/* ---- Casters ---------------------------------------------------------------------------------- */

enum { MSD_SUN = 1, MSD_POINT = 2 };

typedef struct msd_caster {
    double center[3];  /* world: a sphere around the caster in any pose */
    float radius;
    float sun_margin;  /* casts into a cascade while horizontally within the cascade's radius + this of its centre;
                          negative: wherever the cascade's volume holds it */
    uint32_t views;    /* MSD_SUN | MSD_POINT: the passes it casts in */
    int32_t reserved;  /* 0 */
} msd_caster;

/* One posed model of a caster (a body, each garment on it). Everything pointed to is copied. */
typedef struct msd_model {
    uint32_t vertex_array;
    uint32_t influences;        /* buffer texture; 0 = no skin */
    uint32_t morph_records;     /* buffer texture; 0 = no morphs */
    int32_t joint_count;        /* 1 .. 16000 */
    int32_t morph_count;        /* 0 .. 1024 */
    int32_t range_count;        /* 0 = nothing to draw */
    const int32_t* ranges;      /* first index, index count: a pair each */
    const float* joints;        /* 16 a joint */
    const float* base;          /* 16, model to render space; NULL = the joints are in render space */
    const float* morph_weights; /* one a target, in the range the target allows */
} msd_model;

/* A new frame: forgets the casters and both plans. */
int32_t msd_casters_clear(msd_pass* pass);
/* Returns the first one's index; the others follow. */
int32_t msd_casters_add(msd_pass* pass, const msd_caster* casters, int32_t count);
/* The casters a planned view sees that were not named before, this frame. Writes up to `capacity` indices and returns
 * how many; call again when it returned `capacity`. */
int32_t msd_casters_wanted(msd_pass* pass, int32_t* out, int32_t capacity);
int32_t msd_casters_model(msd_pass* pass, int32_t caster, const msd_model* model);

/* ---- The sun ---------------------------------------------------------------------------------- */

typedef struct msd_sun_settings {
    int32_t resolution;  /* 16 .. 16384 */
    int32_t layers;      /* 1 .. MLT_MAX_CASCADES */
    float offset_factor; /* polygon offset, away from the light */
    float offset_units;
} msd_sun_settings;

/* The map: a depth array for sampler2DArrayShadow. A new size loses what every layer holds: plan them all. */
int32_t msd_sun_set(msd_pass* pass, const msd_sun_settings* settings);

/* A cascade that is drawn again. The others keep their depth. Casters and terrain nearer to the light than the view's
 * near plane still cast (flattened onto it), however far off: a low sun throws the shadow of a tree a long way, and every
 * cascade has to agree on it. */
typedef struct msd_sun_view {
    float view_projection[16]; /* render space */
    float center[3];           /* of the cascade's bounding sphere, render space */
    float radius;
    int32_t layer;
    int32_t reserved; /* 0 */
} msd_sun_view;

int32_t msd_sun_plan(msd_pass* pass, const int64_t origin[3], const msd_sun_view* views, int32_t count);
/* `cubes` may be NULL (no terrain). `block_textures`: the GL_TEXTURE_2D_ARRAY cutout faces are tested against. */
int32_t msd_sun_draw(msd_pass* pass, mtr_cubes* cubes, uint32_t block_textures);
/* Binds the map on `unit`; the active texture is restored. Nothing to bind before the first draw. */
int32_t msd_sun_bind(const msd_pass* pass, int32_t unit);

/* ---- Point lights ------------------------------------------------------------------------------ */

/* A caster that throws no shadow in one light: whoever carries it, the fire around it. */
typedef struct msd_exclusion {
    int32_t light;
    int32_t caster;
} msd_exclusion;

/* mlt_pshadow_plan for `count` lights at `positions` (render space, xyz each), over the cubes that may draw (`cubes`
 * may be NULL) and the casters of MSD_POINT. */
int32_t msd_point_plan(msd_pass* pass, mtr_cubes* cubes, mlt_pshadow* shadows, const int64_t origin[3],
                       const float* positions, int32_t count, const msd_exclusion* exclusions, int32_t exclusion_count);
/* Terrain into the cached layers that refresh, casters into the live ones, then the live array on `unit`. With the
 * `cubes` and `shadows` of the plan. */
int32_t msd_point_draw(msd_pass* pass, mtr_cubes* cubes, mlt_pshadow* shadows, uint32_t block_textures, int32_t unit);

/* ---- Counters ----------------------------------------------------------------------------------- */

typedef struct msd_stats {
    int64_t uploaded_bytes; /* poses and lists, since create */
    int32_t casters;        /* added since the last msd_casters_clear */
    int32_t models;         /* .. and the models given for them */
    /* The last draw of each pass: [0] sun, [1] point lights. */
    int32_t views[2];       /* with casters */
    int32_t instances[2];   /* models drawn, over all views */
    int32_t draws[2];       /* draw calls for them */
    int32_t terrain[2];     /* layers whose terrain was drawn */
} msd_stats;
int32_t msd_stats_of(const msd_pass* pass, msd_stats* out);

#ifdef __cplusplus
}
#endif
