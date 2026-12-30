/* Mason block stamps (mbs_*, OpenMason #219): a block's model as the faces the native mesher places. A mesh (the data of
 * an .omo) and the texture layers of its faces are baked into a stamp; stamps are turned, mirrored and joined into the
 * other shapes a block can stand in, named after the block and its state, and bound to a voxel world (cv_model_define,
 * cv_block_model_bind, cv_block_faces_set). The meshes that show one block outside the world (a drop, the hand, an icon)
 * and a shape's steps come from the same mesh by the same rules. Consumed by Java via FFM
 * (com.openmason.engine.voxel.stamp).
 *
 * SPACE. Meshes and stamps are centred on the cell, [-0.5, 0.5] on each axis; what a world gets is moved to [0, 1].
 * SIDES are cv_quad's faces: 0 top (+Y), 1 bottom, 2 north (-Z), 3 south, 4 east (+X), 5 west.
 *
 * BAKING. Every triangle gets a flat normal, the side it points along and a place:
 *  - FLUSH: it lies on that side's plane of the cell, so the neighbour there can hide it;
 *  - INTERIOR: it is drawn whatever the neighbours are;
 *  - PROTRUDING: it pokes out through exactly one side and goes with the flush faces of that side.
 * Which way a triangle faces comes from the shape, not from its winding, which authored files do not keep: a flush one
 * faces out of the cell; any other one on an axis plane faces away from the solid, found by counting what an axis
 * parallel ray crosses in the shell the triangle belongs to (a model is a union of shells that overlap); one on no axis
 * plane faces away from the cell's middle. A model of one or two upright planes (a plant) is moved to stand on the floor.
 * A flush triangle has the layer of its side, any other one the layer of its own authored face id.
 *
 * Contract notes:
 *  - Lives in libcenda_kernels with its OWN handshake (mbs_abi_version). Only mbs_display_* needs GL (cx_gl_load, the GL
 *    thread).
 *  - A set belongs to one thread while stamps are added or named; after that any number of threads may read and bind it.
 *    Stamps never change and live as long as their set.
 *  - Data passed in is copied before a call returns.
 *  - int32_t functions return a documented non-negative value or MBS_ERR_*; mbs_last_error, per thread, then says why.
 */
#pragma once

#include "cenda/voxel_world.h"
#include "mason/tile_array.h"

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MBS_ABI_VERSION 1

enum { MBS_OK = 0, MBS_NONE = -1, MBS_ERR_ARG = -2, MBS_ERR_WORLD = -3, MBS_ERR_GL = -4, MBS_ERR_MEMORY = -5 };

int32_t mbs_abi_version(void);
const char* mbs_last_error(void);

/* The cube face id (OMO 1.10: 0 front -Z, 1 back, 2 -X, 3 +X, 4 top, 5 bottom) of a side. */
int32_t mbs_cube_face(int32_t side);

/* ---- Input -------------------------------------------------------------------------------------- */

typedef struct mbs_mesh {
    const float* positions;        /* xyz */
    const float* uvs;              /* uv, or NULL */
    const int32_t* indices;        /* three a triangle */
    const int32_t* triangle_faces; /* the authored face id of each triangle, or NULL */
    int32_t vertex_count;
    int32_t index_count;
} mbs_mesh; /* 40 bytes */

/* The texture-array layers of a mesh's faces: those a tile array holds for (block, state), or, without one, given here.
 * An authored id with no layer of its own has the layer of the side its triangle points along. */
typedef struct mbs_layers {
    const mta_tiles* tiles; /* or NULL: */
    const int32_t* authored;
    const int32_t* authored_layers;
    const char* state; /* with tiles; NULL: the block itself */
    int32_t block;     /* with tiles */
    int32_t authored_count;
    int32_t sides[6];
} mbs_layers; /* 64 bytes */

/* ---- Stamps ------------------------------------------------------------------------------------- */

typedef struct mbs_set mbs_set;

mbs_set* mbs_create(void);
void mbs_destroy(mbs_set* set);

/* These return a stamp's number, 0 and up. */
int32_t mbs_bake(mbs_set* set, const mbs_mesh* mesh, const mbs_layers* layers);
int32_t mbs_empty(mbs_set* set); /* draws nothing and hides nothing */
/* Turned quarter turns about +Y (one takes south to east); its texture turns with it. No turn returns the stamp itself. */
int32_t mbs_turn(mbs_set* set, int32_t stamp, int32_t quarter_turns);
/* Top to bottom, for a shape that can hang. */
int32_t mbs_flip(mbs_set* set, int32_t stamp);
/* A stamp that fills one half of its cell, moved to the half at `side`; its texture goes on there instead of repeating. */
int32_t mbs_other_half(mbs_set* set, int32_t stamp, int32_t side);
/* Two halves as one whole cell, without the two faces that touch. */
int32_t mbs_join(mbs_set* set, int32_t half, int32_t other);

/* Whether two stamps have the same faces, layers included: 1 or 0. */
int32_t mbs_same(const mbs_set* set, int32_t a, int32_t b);
/* The sides (bit = side) whose plane the stamp fills, so that it hides the neighbour's face there. */
int32_t mbs_occludes(const mbs_set* set, int32_t stamp);

enum { MBS_CUBE = 1, MBS_CUBE_WITH_RELIEF = 2 /* and geometry that pokes out of it */ };
/* What the stamp is a plain unit cube is: six whole square faces, a layer each, nothing inside. 0 when it is none. */
int32_t mbs_cube(const mbs_set* set, int32_t stamp);

typedef struct mbs_vertex {
    float position[3];
    float normal[3];
    float uv[2];
    float layer;
} mbs_vertex; /* 36 bytes */

#define MBS_BUCKETS 48
/* A stamp's triangles, three vertices each. `counts` (or NULL) gets the vertices of each bucket, in the order they come:
 * the flush ones by side, the interior ones by the side they point along, the protruding ones by the side they poke
 * through and then by the one they point along. Returns the number of vertices, writes at most `cap`. */
int32_t mbs_vertices(const mbs_set* set, int32_t stamp, int32_t counts[MBS_BUCKETS], mbs_vertex* out, int32_t cap);

/* ---- Names -------------------------------------------------------------------------------------- */
/* A block's stamps by state; `state` NULL is the block without one. */

int32_t mbs_put(mbs_set* set, int32_t block, const char* state, int32_t stamp);
/* The stamp under exactly that name, or MBS_NONE. */
int32_t mbs_find(const mbs_set* set, int32_t block, const char* state);
/* The names of a block's states, zero-terminated one after another, in the order they were put. Returns the bytes needed,
 * writes them when they fit `cap`. */
int32_t mbs_states(const mbs_set* set, int32_t block, char* out, int32_t cap);
/* Every block that has a stamp of its own under `state`, one that differs from its stamp without a state, by block id.
 * Returns their number, writes at most `cap` of each. */
int32_t mbs_with_state(const mbs_set* set, const char* state, int32_t* blocks, int32_t* stamps, int32_t cap);

/* ---- In a world --------------------------------------------------------------------------------- */

enum {
    MBS_NEVER_CULL = 1,  /* no neighbour hides any of it (a cross of two planes) */
    MBS_OPEN_SIDES = 2,  /* nor a side the stamp does not fill */
    MBS_OPEN_COLUMN = 4, /* when it reaches out of its cell upwards or downwards, no neighbour there hides any of it: the
                            cells it reaches into hold the same block */
    MBS_FLUSH_ONLY = 8   /* leaves out what is not flush */
};

/* How a stamp is drawn as a world's model. */
typedef struct mbs_look {
    uint32_t rules;   /* MBS_NEVER_CULL .. */
    uint32_t flags;   /* of cv_model_quad: translucent, cutout, no AO */
    float height;     /* 1; less squashes it onto the floor: its sides show that much of their texture and no neighbour
                         hides its top */
    float u_shift;    /* added to every u: a whole number changes no texel and can carry a mark to the host's shader */
} mbs_look; /* 16 bytes */

/* The stamp's quads as a model gets them: two triangles that share an edge, a layer and a normal make one, and what lies
 * outside the range of cv_model_define is cut off. Returns their number, writes at most `cap`; `clipped` (or NULL) says
 * whether something was. */
int32_t mbs_quads(const mbs_set* set, int32_t stamp, const mbs_look* look, cv_model_quad* out, int32_t cap,
                  int32_t* clipped);

/* A stamp as a world's model, for a block in a state. */
typedef struct mbs_binding {
    int32_t stamp;       /* defined as `model`; negative: `model` as it is */
    int32_t model;       /* negative, without a stamp: takes the binding away */
    int32_t block;       /* negative: only defines the model */
    int32_t state_layer; /* as in cv_block_model_bind; negative: every state */
    int32_t state_value;
    mbs_look look;
    int32_t result;      /* out: 0; 1 when it had to be cut to the world's range; MBS_ERR_WORLD when the world refuses it,
                            and then nothing is bound */
} mbs_binding; /* 40 bytes */

/* All of them in their order and as one change of the world, however many there are: a block model for a mesh, a facing and
 * its layers. Returns how many have a result that is not 0; mbs_last_error is about the last refused one. */
int32_t mbs_bind(const mbs_set* set, cv_world* world, mbs_binding* bindings, int32_t count);

/* The texture of each side of a stamp that mbs_cube calls a cube. */
int32_t mbs_face_textures(const mbs_set* set, int32_t stamp, int32_t alpha_test, cv_face_tex out[6]);
/* The same, set as the block's (cv_block_faces_set). */
int32_t mbs_bind_faces(const mbs_set* set, int32_t stamp, int32_t alpha_test, cv_world* world, int32_t block);

/* ---- Straight from a mesh ----------------------------------------------------------------------- */

/* 1 when every triangle lies on one of at most two upright planes: a pane, or two that cross. */
int32_t mbs_is_upright(const mbs_mesh* mesh);

typedef struct mbs_step {
    float min_x, min_z, max_x, max_z; /* in the cell, [0, 1] */
    float top;                        /* above the cell's floor, at most 1 */
} mbs_step; /* 20 bytes */
/* The upward surfaces above the floor, one for each triangle. Returns their number, writes at most `cap`. */
int32_t mbs_steps(const mbs_mesh* mesh, mbs_step* out, int32_t cap);

/* A mesh to show one block with: x y z, u v, layer a vertex, at attributes 0, 1 and 4. */
typedef struct mbs_display mbs_display;

enum { MBS_ONE_LAYER = 1 /* the whole model has the layer of the top side */ };

/* The vertices of a model scaled to fit [-0.5, 0.5]: with MBS_ONE_LAYER the mesh's own, drawn by its indices, else three
 * for each triangle. Returns their number, writes at most `cap` (6 floats each). */
int32_t mbs_display_vertices(const mbs_mesh* mesh, const mbs_layers* layers, uint32_t flags, float* out, int32_t cap);

mbs_display* mbs_display_model(const mbs_mesh* mesh, const mbs_layers* layers, uint32_t flags);
/* A unit cube with the layers of its six sides. */
mbs_display* mbs_display_cube(const int32_t layers[6]);
/* Draws it with the current program; leaves no vertex array bound. */
int32_t mbs_display_draw(const mbs_display* display);
void mbs_display_destroy(mbs_display* display);

#ifdef __cplusplus
}
#endif
