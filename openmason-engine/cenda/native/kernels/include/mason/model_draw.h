/* Mason model drawing (mmd_*, OpenMason #184): skinned models - their GPU buffers, what of them is drawn, and the draw
 * calls - issued by the engine. A game and the editor viewport draw through the same pass, so a model looks the same in
 * both. Consumed by Java via FFM (com.openmason.engine.rendering.model.draw).
 *
 *  1. MESHES (mmd_mesh): positions, UVs, indices, skin, normals and shape keys on the GPU, edited in place or uploaded
 *     once.
 *  2. PLANS (mmd_plan, no GL): which index ranges each part draws with which material, cut down to the vertex groups an
 *     appearance shows.
 *  3. REMAPS (mmd_remap, no GL): a pose of one skeleton carried over to a model built on a copy of it (clothing).
 *  4. THE PASS (mmd_pass): lit, flat and wireframe draws, one model or many instances of it.
 *  5. TARGETS (mmd_target): offscreen colour + depth cells for thumbnails.
 *
 * Shaders. The host passes the pass's GLSL; the engine's is in /shaders/model/ (lit.vert, lit.frag, flat.vert,
 * flat.frag). Lights and fog come from the engine's blocks (mason/lights.h, mason/atmosphere.h). A host adds shading of
 * its own through the hooks lit.frag names, and sets the uniforms those declare on mmd_pass_program.
 *
 * Attributes: 0 position vec3, 1 uv vec2, 2 skin range uvec2 (first influence, count), 3 morph range uvec2 (first
 * record, count), 4 octahedral normal ivec2 (-32768, -32768 = flat); the element buffer holds uint32.
 *
 * GL state. A draw restores program, vertex array, active texture, depth test and func, culling, blending, depth writes,
 * polygon mode and offset, line width and texture unit 0. It leaves its last buffer textures on units 30 .. 39 (MMD_UNIT_*) and no
 * generic buffer bound. A lit draw without fog puts an empty buffer behind the fog block's binding point (0) when there
 * is none. The state guard (mason/gl_state.h) checks it.
 *
 * Contract notes:
 *  - Lives in libcenda_kernels with its OWN handshake (mmd_abi_version). GL 3.3 from cx_gl_load.
 *  - Plans and remaps need no GL. Everything else is for the GL thread. No object is shared between threads.
 *  - Matrices are column-major floats. Data passed in is copied before a call returns.
 *  - int32_t functions return MMD_OK (or a documented non-negative value) or MMD_ERR_*; mmd_last_error then says why.
 */
#pragma once

#include <stdint.h>

#include "cenda/model_mask.h"
#include "cenda/rig.h"
#include "mason/model_load.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MMD_ABI_VERSION 3

enum { MMD_OK = 0, MMD_ERR_ARG = -1, MMD_ERR_STATE = -2, MMD_ERR_GL = -3, MMD_ERR_MEMORY = -4 };

/* Texture units, as the engine's GLSL has them. */
enum {
    MMD_UNIT_ALBEDO = 0,
    MMD_UNIT_DYE = 30,
    MMD_UNIT_JOINTS = 31,
    MMD_UNIT_INFLUENCES = 32,
    MMD_UNIT_MORPH_RECORDS = 33,
    MMD_UNIT_MORPH_NORMALS = 34,
    MMD_UNIT_MORPH_WEIGHTS = 35,
    MMD_UNIT_RING_RANGES = 36,
    MMD_UNIT_RING_DATA = 37,
    MMD_UNIT_REST_POSITIONS = 38,
    MMD_UNIT_SKIN_RANGES = 39
};

int32_t mmd_abi_version(void);
const char* mmd_last_error(void);

/* ---- 1. Meshes --------------------------------------------------------------------------------- */

typedef struct mmd_mesh mmd_mesh;

/* `dynamic`: edited in place. Only a mesh that is not gets skinned normal rings (cr_skin_normal_rings). */
mmd_mesh* mmd_mesh_create(int32_t dynamic);
void mmd_mesh_destroy(mmd_mesh* mesh);

/* Vertices [first, first + count) of `total`: 3 floats a position, 2 a UV, 2 int16 a normal. A total the buffer does
 * not hold yet makes a new one, and then the range must be all of it. total 0 empties it (normals: all flat). */
int32_t mmd_mesh_positions(mmd_mesh* mesh, const float* xyz, int32_t first, int32_t count, int32_t total);
int32_t mmd_mesh_uvs(mmd_mesh* mesh, const float* uv, int32_t first, int32_t count, int32_t total);
int32_t mmd_mesh_normals(mmd_mesh* mesh, const int16_t* octahedral, int32_t first, int32_t count, int32_t total);
int32_t mmd_mesh_indices(mmd_mesh* mesh, const int32_t* indices, int32_t count);
/* cr_skin_pack's packing: 2 uint32 a vertex, 2 uint16 an influence. After positions and indices. ranges NULL: none. */
int32_t mmd_mesh_skin(mmd_mesh* mesh, const uint32_t* ranges, int32_t vertices, const uint16_t* influences,
                      int32_t influence_count);
/* The shape keys, for as many vertices as there are positions; NULL: none. They must live as long as they are set. */
int32_t mmd_mesh_morphs(mmd_mesh* mesh, const cr_morphs* morphs);
/* The keys' weights for draws until the next call, clamped to each target's range. NULL: every target's default. A lit
 * or flat draw does this itself; it is for a pass of the host's own. */
int32_t mmd_mesh_weights(mmd_mesh* mesh, const float* weights, int32_t count);

/* What those are for `weights` (NULL: the defaults), without sending them. Writes up to `capacity`, returns how many keys the
 * mesh has. */
int32_t mmd_mesh_weights_of(const mmd_mesh* mesh, const float* weights, int32_t count, float* out, int32_t capacity);
/* All of a loaded model at once. It must live as long as the mesh: the shape keys are read from it. */
int32_t mmd_mesh_model(mmd_mesh* mesh, const mml_model* model);

enum { MMD_MESH_SKIN = 1, MMD_MESH_NORMALS = 2, MMD_MESH_MORPHS = 4, MMD_MESH_MORPH_NORMALS = 8, MMD_MESH_RINGS = 16 };

/* For passes of the host's own (picking) and the shadow pass. Names are 0 where the mesh has no such data. */
typedef struct mmd_mesh_info {
    int64_t bytes;          /* GPU memory held */
    int64_t uploaded_bytes; /* sent since create */
    uint32_t vertex_array;
    uint32_t buffer_textures[8]; /* MMD_UNIT_INFLUENCES .. MMD_UNIT_SKIN_RANGES, in that order */
    int32_t vertices;
    int32_t indices;
    uint32_t has; /* MMD_MESH_* */
} mmd_mesh_info;
int32_t mmd_mesh_info_of(const mmd_mesh* mesh, mmd_mesh_info* out);

/* ---- 2. Plans ---------------------------------------------------------------------------------- */

typedef struct mmd_plan mmd_plan;

/* One face of a part, in the order they draw. */
typedef struct mmd_face {
    int32_t part;     /* 0 .. part_count - 1, never going down */
    int32_t material;
    int32_t first;    /* index range */
    int32_t count;
    int32_t lit;      /* 0: the lit pass leaves it out (its material has no picture) */
} mmd_face;

/* Neighbouring faces of one part (and, for the lit pass, one material) become one range; nothing is reordered.
 * `mask` (may be NULL) is over the index buffer the plan draws, and must live as long as the plan. */
mmd_plan* mmd_plan_create(const mmd_face* faces, int32_t face_count, int32_t part_count, int32_t index_count,
                          const co_mask_plan* mask);
/* What a loaded model draws, its vertex groups with it. It must live as long as the plan. */
mmd_plan* mmd_plan_model(const mml_model* model);
/* One part of triangles that each name a material: grouped by it, in order of first appearance. order_out[slot] = the
 * triangle that belongs at triangle `slot` of the index buffer to upload. */
mmd_plan* mmd_plan_sorted(const int32_t* materials, int32_t triangle_count, const co_mask_plan* mask, int32_t* order_out);
void mmd_plan_destroy(mmd_plan* plan);
int32_t mmd_plan_parts(const mmd_plan* plan);

/* What is left when the vertex groups `hidden` are hidden and, unless there are none, only `kept` ones kept (co_mask_
 * ranges; names the model lacks are ignored): a number for mmd_draw.mask, the same for the same sets. 0 = everything. */
int32_t mmd_plan_mask(mmd_plan* plan, const char* const* hidden, int32_t hidden_count, const char* const* kept,
                      int32_t kept_count);

typedef struct mmd_batch {
    int32_t material; /* 0 in the ranges that ignore materials */
    int32_t first;
    int32_t count;
} mmd_batch;
/* A part's ranges under a mask: the lit pass's, or (lit 0) those of every face. Returns how many there are and writes up
 * to `capacity`. A part the plan has not has none. */
int32_t mmd_plan_batches(const mmd_plan* plan, int32_t mask, int32_t part, int32_t lit, mmd_batch* out, int32_t capacity);
/* The materials of lit faces, ascending. As above. */
int32_t mmd_plan_materials(const mmd_plan* plan, int32_t* out, int32_t capacity);
/* Every face of the parts whose bit is set (parts NULL: all), neighbours merged across parts: (first, count) pairs for a
 * pass that looks at nothing else, a shadow. Returns the pairs there are, writes up to `capacity` pairs. */
int32_t mmd_plan_ranges(const mmd_plan* plan, int32_t mask, const uint64_t* parts, int32_t part_words, int32_t* out,
                        int32_t capacity);

/* ---- 3. Remaps --------------------------------------------------------------------------------- */

typedef struct mmd_remap mmd_remap;

/* Matches every joint of `model` to one of `host`: a bone by id, else by name; a part (the model's own mesh) by name,
 * else the host's first root part. NULL when a bone has no match; mmd_last_error names it. Keeps neither rig. */
mmd_remap* mmd_remap_create(const cr_rig* model, const cr_rig* host);
void mmd_remap_destroy(mmd_remap* remap);
/* How many joints the model has; out (may be NULL) gets the host's joint of each. */
int32_t mmd_remap_joints(const mmd_remap* remap, int32_t* out);
/* The host's skin matrices as the model's. MMD_ERR_ARG when the host's pose has fewer joints than the remap reads. */
int32_t mmd_remap_apply(const mmd_remap* remap, const float* host_joints, int32_t host_joint_count, float* out);

/* ---- 4. The pass ------------------------------------------------------------------------------- */

typedef struct mmd_pass mmd_pass;

typedef struct mmd_pass_desc {
    const char* lit_vertex;
    const char* lit_fragment;
    const char* flat_vertex;
    const char* flat_fragment;
} mmd_pass_desc;

/* GL. NULL when a program does not build; mmd_last_error has the log. */
mmd_pass* mmd_pass_create(const mmd_pass_desc* desc);
void mmd_pass_destroy(mmd_pass* pass);
/* The lit program, for the host's uniforms and MasonLights' block. */
uint32_t mmd_pass_program(const mmd_pass* pass);

/* The camera and the light a frame's models share. */
typedef struct mmd_view {
    float view[16];
    float projection[16];
    float camera[3];        /* where fog is measured from */
    float ambient;          /* 0 .. 1 */
    float key_direction[3]; /* toward the sun, the moon or a lamp */
    int32_t fog;            /* 1: the engine's fog block */
} mmd_view;

/* How a material is drawn. A lit range whose material is not listed is left out. */
typedef struct mmd_material {
    int32_t id;
    uint32_t texture;  /* 0: `color` alone */
    float color[4];    /* multiplies the texture */
    int32_t dye;       /* 0 none, 1 tints[0] on everything, 2 the four tints by the RGBA of dye_mask */
    uint32_t dye_mask;
    float tints[12];   /* 4 x rgb */
} mmd_material;

enum {
    MMD_TRANSLUCENT = 1, /* blended over what is there, without depth writes */
    MMD_TRANSITION = 2   /* the model is one sprite turning into another: its textures are the pictures cenda/sprite_mesh.h
                            describes, drawn at the time `transition`. A flat draw and a shadow show both sprites. */
};

typedef struct mmd_draw {
    const mmd_mesh* mesh;
    const mmd_plan* plan;
    int32_t mask;                  /* mmd_plan_mask */
    int32_t instances;             /* >= 1 */
    const float* joints;           /* 16 a joint, one instance after another. A mesh without a skin has one a part. */
    int32_t joint_count;           /* of one instance */
    int32_t material_count;
    const mmd_material* materials; /* lit draws only */
    const float* model;            /* 16, after the joints, for every instance; NULL = identity */
    const float* light;            /* 2 an instance: sky light 0 .. 1, own glow. NULL = 1, 0 */
    const uint64_t* parts;         /* a bit for each part that draws; NULL = all */
    int32_t part_words;
    int32_t weight_count;
    const float* weights;          /* shape keys, for every instance; NULL = their defaults */
    const float* looks;            /* 4 a part, for the host's hooks (u_partLook); NULL = 1, 0, 0, 0 */
    uint32_t flags;                /* MMD_TRANSLUCENT, MMD_TRANSITION */
    float transition;              /* 0 .. 1 */
} mmd_draw;

/* Textured and lit. Depth test LESS, both sides of a face. Returns the draw calls. */
int32_t mmd_draw_lit(mmd_pass* pass, const mmd_view* view, const mmd_draw* draw);
enum {
    MMD_FILLED = 0,
    MMD_WIRE_THROUGH = 1, /* the faces' edges as lines, through everything */
    MMD_WIRE_TESTED = 2   /* .. where the scene does not hide them */
};
/* One colour, every face. The view's matrices alone are read. Debug draw (mason/debug_draw.h) queues wireframes. */
int32_t mmd_draw_flat(mmd_pass* pass, const mmd_view* view, const mmd_draw* draw, const float color[4], int32_t wireframe);

/* ---- 5. Targets -------------------------------------------------------------------------------- */

typedef struct mmd_target mmd_target;

mmd_target* mmd_target_create(void);
void mmd_target_destroy(mmd_target* target);
/* Makes the target width x height (another size loses its contents, and all of it starts transparent) and opens the
 * cell: bound, viewport and scissor on it, cleared to transparent and far, depth test and writes on, no blending. The
 * host draws, then calls mmd_target_end, which restores framebuffer, viewport, scissor, colour mask, clear colour and
 * depth and blend state. */
int32_t mmd_target_begin(mmd_target* target, int32_t width, int32_t height, int32_t x, int32_t y, int32_t cell_width,
                         int32_t cell_height);
int32_t mmd_target_end(mmd_target* target);
/* RGBA8, linear, clamped, bottom row first; 0 before the first cell. */
uint32_t mmd_target_texture(const mmd_target* target);

#ifdef __cplusplus
}
#endif
