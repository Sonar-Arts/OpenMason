/* Mason terrain (mtr_*, OpenMason #145): the GPU memory and the draw calls of a voxel world's terrain - cube
 * meshes, far nodes, shadows and stand-ins - issued by the engine. Consumed by Java via FFM
 * (com.openmason.engine.voxel.terrain.MasonTerrain).
 *
 * The HOST binds the shader, sets its uniforms, the depth / blend / cull state and the render target, and says
 * WHAT to draw; the engine owns everything below that. Two objects over one context:
 *
 *  1. CONTEXT (mtr_context): the upload ring, the shared quad indices, the memory count.
 *  2. CUBES (mtr_cubes): the near world. Takes the streamer's meshes (cv_gpu_mesh), walks the visibility graph
 *     from the camera (cv_visible_cubes) and draws the camera pass (GPU culling with occlusion where GL 4.3
 *     is there, else the same tests on the CPU), light passes, ice and water back to front, and boxes for what
 *     is visible but not loaded.
 *  3. NODES (mtr_nodes): the octree LOD's meshes (cv_lod_mesh) in shared memory, cross-faded, one draw call for
 *     all solid ones.
 *
 * REGIONS are 256^3 blocks (8^3 cubes): one vertex buffer, one vertex array and one draw call each. Positions in
 * a mesh are relative to its region; the shader adds vertex attribute 5, vec4(origin, scale or format tag), the
 * region's corner relative to the render ORIGIN. Every drawing call takes that origin (int64 blocks) and writes
 * the attribute again when it moved, so the host has nothing to re-bake.
 *
 * What the shader reads: attributes 0..4 (position, uv, normal, flags, layer) for vertex formats; for PULLED
 * formats the records of 16 bytes per quad, a usamplerBuffer on the context's quad unit, by gl_VertexID.
 *
 * GL state. Drawing leaves vertex array 0, active texture unit 0, no buffer texture on the quad unit and no
 * generic buffer bound, and changes nothing else; mtr_cubes_draw_proxies also leaves program 0, face culling and
 * polygon offset off. The state guard (mason/gl_state.h) checks it.
 *
 * Contract notes:
 *  - Lives in libcenda_kernels with its OWN handshake (mtr_abi_version). GL 3.3 from cx_gl_load; GL 4.3 and
 *    ARB_sparse_buffer are used when there.
 *  - One thread, the GL thread, for a context and everything made from it. Creating objects needs no GL; the
 *    first mesh does.
 *  - int32_t functions return MTR_OK (or a documented non-negative value) or MTR_ERR_*; mtr_last_error then
 *    says why.
 */
#pragma once

#include <stdint.h>

#include "cenda/voxel_world.h"
#include "mason/lights.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MTR_ABI_VERSION 4

enum { MTR_OK = 0, MTR_ERR_ARG = -1, MTR_ERR_STATE = -2, MTR_ERR_GL = -3, MTR_ERR_MEMORY = -4 };

int32_t mtr_abi_version(void);
const char* mtr_last_error(void);

/* ---- 1. Context ------------------------------------------------------------------------------ */

typedef struct mtr_context mtr_context;

enum {
    MTR_SPARSE = 1,  /* grow by committing pages (ARB_sparse_buffer) where the pool's policy asks for it */
    MTR_STAGING = 2, /* upload through a persistently mapped ring (GL 4.4 / ARB_buffer_storage) */
    MTR_DRY = 4      /* bookkeeping only, no GL: what the memory of a mesh sequence would be (64 KiB pages) */
};

/* `quad_unit`: the texture unit the shaders read pulled quads on. */
mtr_context* mtr_context_create(int32_t flags, int32_t quad_unit);
/* After everything made from it. */
void mtr_context_destroy(mtr_context* context);
/* GPU bytes: out[0] the meshes' buffers (committed pages only), out[1] the upload ring. */
int32_t mtr_context_bytes(const mtr_context* context, int64_t out[2]);

/* ---- 2. Cubes --------------------------------------------------------------------------------- */

typedef struct mtr_cubes mtr_cubes;

enum {
    MTR_GPU_CULL = 1,  /* cull on the GPU where GL 4.3 is there */
    MTR_OCCLUSION = 2, /* .. and skip what this frame's depth hides, in the camera pass */
    MTR_WALK = 4       /* visibility walk; without it every cube in the frustum counts as visible */
};

typedef struct mtr_cubes_desc {
    int64_t min_cube_y;  /* the world's vertical bounds, cubes: [min, max) */
    int64_t max_cube_y;
    float mesh_reach;    /* blocks a mesh may stick out of its region (oversize models) */
    float water_reach;   /* room above and below water for waves */
    int32_t flags;
    int32_t max_proxies; /* most stand-in boxes a frame */
} mtr_cubes_desc;

mtr_cubes* mtr_cubes_create(mtr_context* context, const mtr_cubes_desc* desc);
void mtr_cubes_destroy(mtr_cubes* cubes);

/* Uploads a cube's mesh in place of its last one. Returns 1, or 0 for an empty mesh (the cube then has none);
 * on failure the cube has none either and should be asked for again. `ready`: its column is ready already. */
int32_t mtr_cubes_accept(mtr_cubes* cubes, const cv_gpu_mesh* mesh, int32_t ready);
int32_t mtr_cubes_drop(mtr_cubes* cubes, int64_t cx, int64_t cy, int64_t cz);
int32_t mtr_cubes_clear(mtr_cubes* cubes);

/* Handover to far terrain: while it is on, cubes of columns that are not ready stay hidden (something else
 * draws there). */
int32_t mtr_cubes_set_ready(mtr_cubes* cubes, int64_t cx, int64_t cz, int32_t ready);
int32_t mtr_cubes_ready(const mtr_cubes* cubes, int64_t cx, int64_t cz);
int32_t mtr_cubes_set_handover(mtr_cubes* cubes, int32_t on);

/* Once a frame, before its first draw: closes the last frame's counters, trims. */
int32_t mtr_cubes_begin_frame(mtr_cubes* cubes);

typedef struct mtr_view {
    float view_projection[16]; /* of positions relative to `origin`, column-major */
    int64_t origin[3];         /* the render origin, blocks */
    double camera[3];          /* world blocks */
    int32_t radius;            /* render distance, blocks */
    int32_t reserved;
} mtr_view;

typedef struct mtr_visible {
    int64_t missing_total; /* visible cubes that are not loaded */
    int64_t walk_nanos;
    int32_t walked;        /* 0: no walk (off, failed, no world, camera outside the bounds): frustum only */
    int32_t cubes;         /* visible cubes with a mesh, that may draw */
    int32_t missing;       /* .. of missing_total, offered to the stand-ins */
    int32_t translucent;   /* visible cubes with ice or glass */
    int32_t water;
    int32_t walk_radius;   /* cubes */
} mtr_visible;

/* Finds this frame's visible cubes for the calls below. `world` may be NULL (no walk). No GL. */
int32_t mtr_cubes_view(mtr_cubes* cubes, cv_world* world, const mtr_view* view, mtr_visible* out);

/* Opaque terrain of the view, into the bound framebuffer. With occlusion the depth buffer must hold nothing
 * nearer than the sky yet.
 *
 * With a `depth_program` everything is drawn twice, so that it is shaded once: first by that program, no colour
 * written, then by the current one, no depth written, where the depth is its own. A program that discards writes
 * its depth only after it has run, so without this hidden cut-outs and what lies behind them are shaded too. The
 * depth program must place vertices as the current one does (an invariant gl_Position) and discard the same
 * fragments. 0 = draw once. The program, the depth function and mask and the colour mask are put back. */
int32_t mtr_cubes_draw_camera(mtr_cubes* cubes, uint32_t depth_program);

enum { MTR_LAYER_SOLID = 0, MTR_LAYER_WATER = 1, MTR_LAYER_STAMP = 2, MTR_LAYER_TRANSLUCENT = 3, MTR_LAYERS = 4 };

/* The view's cubes with this layer (MTR_LAYER_WATER, MTR_LAYER_TRANSLUCENT), farthest first. */
int32_t mtr_cubes_draw_layer(mtr_cubes* cubes, int32_t layer);

/* Opaque terrain a parallel light sees, whatever the camera does. `view_projection` as in mtr_view. Also draws what lies
 * before its near plane, which still casts into the view: the caller turns GL_DEPTH_CLAMP on (msd_sun_draw does). */
int32_t mtr_cubes_draw_light(mtr_cubes* cubes, const float view_projection[16], const int64_t origin[3]);

/* Point-light shadows: plans the lights' faces over the cubes that may draw (mlt_pshadow_plan) and the host's
 * moving casters (may be NULL, 0), then draws the terrain one face sees. */
int32_t mtr_cubes_plan_shadows(mtr_cubes* cubes, mlt_pshadow* shadows, const int64_t origin[3],
                               const float* positions, int32_t count, const mlt_pshadow_caster* casters,
                               int32_t caster_count);
int32_t mtr_cubes_draw_shadow(mtr_cubes* cubes, const mlt_pshadow* shadows, int32_t light, int32_t face);

/* Boxes of one colour where the view saw cubes that are not loaded, so a cave mouth looks far away instead of
 * open to the sky. Own shader; depth test and writes as the host has them. Returns how many. */
int32_t mtr_cubes_draw_proxies(mtr_cubes* cubes, const float color[3]);

typedef struct mtr_cubes_stats {
    int64_t uploads, drops, failures; /* since create */
    int64_t layer_bytes[MTR_LAYERS];
    int32_t layer_regions[MTR_LAYERS];
    int32_t layer_meshes[MTR_LAYERS]; /* draw commands of all live meshes */
    int32_t cubes;                    /* with a mesh */
    int32_t gpu_cull;                 /* 1 in use, 0 not, -1 the driver refused it (mtr_last_error said why) */
    /* The last closed frame. */
    int32_t draws, commands;          /* culled on the CPU */
    int32_t gpu_draws, gpu_commands;  /* culled on the GPU */
    int32_t regions_skipped;          /* outside a pass's frustum as a whole */
    int32_t hidden;                   /* by the handover */
    int32_t occlusion;                /* 1 when the camera pass uses it */
    int32_t occlusion_skipped;        /* 1: the target is multisampled, so its depth cannot be read */
    int32_t early_commands, late_commands;
    int32_t reserved[2];
    int64_t gpu_frame;                /* the GPU's own counters, a few frames old; -1 none yet */
    int32_t early_drawn, tested, occluded, late_drawn;
} mtr_cubes_stats;
int32_t mtr_cubes_stats_of(mtr_cubes* cubes, mtr_cubes_stats* out);

/* ---- 3. Nodes --------------------------------------------------------------------------------- */

typedef struct mtr_nodes mtr_nodes;

/* A shown node fades in over 1 / `fade_per_second`; a hidden one stays `hold_seconds` so its replacement is
 * there first. */
mtr_nodes* mtr_nodes_create(mtr_context* context, float fade_per_second, float hold_seconds);
void mtr_nodes_destroy(mtr_nodes* nodes);
int32_t mtr_nodes_clear(mtr_nodes* nodes);

/* Shows a node, or replaces the mesh of a shown one. `snap`: solid at once. */
int32_t mtr_nodes_show(mtr_nodes* nodes, const cv_lod_mesh* mesh, int32_t snap);
int32_t mtr_nodes_hide(mtr_nodes* nodes, int32_t level, int64_t nx, int64_t ny, int64_t nz);

/* Once a frame: moves the fades on by `seconds`, frees what is gone and picks the nodes in the frustum, nearest
 * first if `sorted`. Returns how many. */
int32_t mtr_nodes_view(mtr_nodes* nodes, const float view_projection[16], const int64_t origin[3], float seconds,
                       int32_t sorted);

enum { MTR_NODES_TERRAIN = 0, MTR_NODES_WATER = 1 };
/* The view's solid nodes: sets no uniform, so a depth pass can draw them the same way. */
int32_t mtr_nodes_draw_solid(mtr_nodes* nodes, int32_t layer);
/* .. and those under a cross-fade, one by one: `fade_uniform` of the bound program gets each one's opacity,
 * and 1 at the end. */
int32_t mtr_nodes_draw_fading(mtr_nodes* nodes, int32_t layer, int32_t fade_uniform);

typedef struct mtr_nodes_stats {
    int64_t bytes;      /* GPU memory held */
    int64_t used_bytes;
    int64_t uploads;
    int32_t nodes;
    int32_t drawn;      /* terrain, in the last view */
    int32_t culled;
    int32_t draws;      /* draw calls since the last view */
    int32_t per_level[CV_LOD_MAX_LEVEL + 1];
    int32_t reserved;
} mtr_nodes_stats;
int32_t mtr_nodes_stats_of(const mtr_nodes* nodes, mtr_nodes_stats* out);

#ifdef __cplusplus
}
#endif
