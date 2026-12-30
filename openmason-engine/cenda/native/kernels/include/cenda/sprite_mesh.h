/* Cenda sprite mesh - a sprite texture (RGBA pixels, e.g. a 16 x 16 item sprite) as a closed, textured 3D mesh: the
 * "extruded sprite" item model that replaces one cube per pixel. Part of the co_* ABI (CO_ABI_VERSION 1: these
 * functions are additions; the result codes and co_last_error are cenda/model.h's).
 *
 * ERRORS: co_sprite_mesh_build returns NULL on failure, the other functions CO_OK / a count >= 0 / a negative
 * CO_ERR_* (-1 where documented); co_last_error() (model.h; the one store behind every co_* header) says why. A
 * successful call clears it. No exception crosses this ABI.
 *
 * THREADING: a result is immutable once built; any number of threads may read one at once. co_sprite_mesh_build is
 * reentrant (errors are per thread).
 *
 * ------------------------------------------------------------------------------------------------------------------
 * INPUT. `argb` holds width x height pixels, row-major, image row 0 at the TOP; each pixel a uint32 0xAARRGGBB (a Java
 * int from BufferedImage.getRGB / an ARGB int[]). Only alpha is read: a pixel is OPAQUE when alpha >= alpha_threshold
 * (0 = every pixel, 256 = none). An image with no opaque pixel, or width / height 0, gives an EMPTY result (0 quads),
 * not an error.
 *
 * FACING (2026-12-04): the picture follows Open Mason's model standard - its FRONT faces -Z, up +Y, like every
 * model. Seen from the front (a viewer on -Z looking toward +Z) the image reads normally:
 * its top is +Y and its RIGHT edge is at -X. Before 2026-12-04 the front faced +Z; the current output is exactly that
 * old output turned half a turn about +Y (x -> -x, z -> -z on positions and normals, same quads, order, UVs, face
 * ids and indices) when origin_x and center_z are negated (ctest sprite_mesh compares against frozen old outputs).
 *
 * LAYOUT. Texel column c (0 .. width) has its LEFT edge (as seen from the front) at X(c) = origin_x - c * pixel_size_x,
 * so columns run toward -X; the grid line k (0 .. height, counted from the BOTTOM of the image) lies at Y(k) =
 * origin_y + k * pixel_size_y. So pixel (x, y) (image coordinates, y down) covers X in [X(x+1), X(x)], Y in
 * [Y(height-1-y), Y(height-y)] and Z in [center_z - depth/2 (front), center_z + depth/2 (back)]. Every coordinate is
 * computed from integer grid indices with exactly these float expressions, so corners shared by neighbouring quads
 * are bit-identical. (Open Mason's item sprite layout - a cell of edge s centred at ((w s)/2 - x s, -(h s)/2 + (h-1-y)
 * s + 0.3, 0) - is origin_x = (w s)/2 + s/2, origin_y = -(h s)/2 - s/2 + 0.3, pixel size s, depth s, center_z 0; the
 * engine's Java SpriteMesher supplies it.)
 *
 * UV CONVENTION (the OMO / editor one): u = px / width, v = py / height, px / py in texel units, v = 0 at the TOP row.
 * A front quad over texels [x0, x1) x [y0, y1) has its bottom-left corner at uv (x0/w, y1/h), its top-left at
 * (x0/w, y0/h).
 *
 * QUADS. Every quad has 4 corners of its own (no corner is shared between quads: flat normal + own UVs), wound
 * counter-clockwise seen from outside (from the side its normal points to), and is split into 2 triangles
 * (c0, c1, c2) and (c0, c2, c3). Quad q owns vertices [4q, 4q+4), triangles 2q and 2q+1, and face id q (one face id =
 * one simple polygon: Open Mason's EditableMesh face-id contract). Directions (CO_SPRITE_DIR_*):
 *   FRONT (-Z) / BACK (+Z): the opaque mask greedily merged into maximal rectangles - row-major scan; at the first
 *     opaque pixel not yet covered, extend the WIDTH first (along the row, over opaque uncovered pixels), then the
 *     HEIGHT (down the image, while the whole next row segment is opaque and uncovered). A rectangle's UVs are exactly
 *     the texel rectangle it covers. The back quads are the front rectangles in the same order, UVs by position (seen
 *     from behind the sprite is mirrored, as a solid sprite would be).
 *   RIGHT (-X: the image's right), LEFT (+X), TOP (+Y), BOTTOM (-Y): a wall on every edge of an opaque pixel whose neighbour in that
 *     direction is transparent or outside the image, spanning the full depth. Consecutive walls of one direction on
 *     one edge line (contiguous pixels of a column for +-X, of a row for +-Y) merge into one quad. Walls around a
 *     transparent hole therefore face INTO the hole. A wall's UVs sample its edge pixels: the run maps along the
 *     run's texels (v for +-X, u for +-Y), the depth maps across the 1-texel width of that column / row (u for +-X,
 *     v for +-Y; the FRONT edge of the wall takes the texel boundary on the wall's side), so with nearest filtering
 *     the strip shows the edge pixels' colours.
 *   CO_SPRITE_MESH_NO_MERGE: one quad per pixel face (front, back and every wall 1 x 1 texel). Then quads meet only
 *     edge to edge (no T-junctions) and the mesh is closed: every edge is shared by exactly two triangles with
 *     opposite directions, except at a corner where two opaque pixels touch only diagonally (that edge has four
 *     triangles, still paired in opposite directions, as voxels would). With merging the surface is closed too but
 *     has T-junctions where a merged edge meets several smaller quads.
 * ORDER (deterministic): all FRONT quads, then all BACK, then the walls RIGHT, LEFT, TOP, BOTTOM; walls +-X column by
 * column (x ascending), runs top to bottom; walls +-Y row by row (image y ascending), runs left to right.
 *
 * TRANSITIONS (co_sprite_mesh_build_transition): one mesh for a sprite that turns into another, texel by texel. Its canvas
 * is as wide and as high as the larger of the two, both centred on it (rounded toward the top left), and layout, UVs and
 * texels are the canvas'. A texel is there while either sprite has it; which one shows is up to the picture and the time
 * t the mesh is drawn with, so there is a wall wherever a neighbour is not there at EVERY time. (Between two texels that
 * both show, such a wall is inside the solid.)
 *   The PICTURE goes with the mesh: width x (3 height) ARGB pixels, one below the other the first sprite, the second (in
 * both a texel that is not there is 0) and each texel's timing: 65535 x start in its R (high byte) and G, 65535 x length
 * in B (high byte) and A. At time t a texel is s = smoothstep(start, start + length, t) of the way. One both sprites have
 * is mixed by s; one only the first has is gone from s = 0.5 on, one only the second has is there from then on. The model
 * pass draws it so (mason/model_draw.h MMD_TRANSITION).
 *
 * LIMITS: width, height >= 0 and width x height <= CO_SPRITE_MESH_MAX_PIXELS (the worst case, a checkerboard without
 * merging, then still fits int32 vertex counts). pixel sizes and depth finite and > 0, origin / center_z finite.
 *
 * ACCESS: the handle owns every array; co_sprite_mesh_array(m, CO_SPRITE_A_*, &ptr) returns the element count and
 * borrows the elements (4 bytes each: float or int32 as listed) until co_sprite_mesh_destroy. Q = quads, V = 4Q
 * vertices, T = 2Q triangles.
 *   CO_SPRITE_A_POSITIONS    float[3V]  xyz per vertex
 *   CO_SPRITE_A_UVS          float[2V]  uv per vertex
 *   CO_SPRITE_A_NORMALS      float[3V]  the quad's unit normal (axis aligned) on each of its vertices
 *   CO_SPRITE_A_INDICES      int32[3T]  (4q, 4q+1, 4q+2), (4q, 4q+2, 4q+3)
 *   CO_SPRITE_A_TRI_FACE_IDS int32[T]   q for triangles 2q and 2q+1
 *   CO_SPRITE_A_QUAD_DIRS    int32[Q]   CO_SPRITE_DIR_* per quad
 *   CO_SPRITE_A_QUAD_TEXELS  int32[4Q]  the texel rectangle the quad samples, image coordinates, half open:
 *                                       x0, y0, x1, y1 (a wall: its 1-texel strip). Its UV bounds are exactly
 *                                       (x0/w, y0/h) - (x1/w, y1/h).
 *   CO_SPRITE_A_PICTURE      uint32[]   a transition's picture; empty for a mesh of one sprite
 *
 * Struct layouts (64-bit; static_asserts in sprite_mesh.cpp):
 *   co_sprite_mesh_params 32 B: float pixel_size_x, pixel_size_y, depth, origin_x, origin_y, center_z;
 *                               int32 alpha_threshold, flags
 *   co_sprite_mesh_info   72 B: int32 width, height, opaque_pixels, quad_count, vertex_count, triangle_count,
 *                               dir_quads[6] (@24); float bounds_min[3] (@48), bounds_max[3] (@60)
 */
#pragma once

#include "cenda/model.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct co_sprite_mesh co_sprite_mesh;

/* width x height limit (89,478,485 = floor(INT32_MAX / 24): 6 quads x 4 vertices per pixel at worst). */
#define CO_SPRITE_MESH_MAX_PIXELS 89478485

/* co_sprite_mesh_params.flags */
enum {
    CO_SPRITE_MESH_NO_MERGE = 1 << 0 /* one quad per pixel face (debugging, T-junction-free output) */
};

/* Quad directions (CO_SPRITE_A_QUAD_DIRS, co_sprite_mesh_info.dir_quads index) = output order. */
enum {
    CO_SPRITE_DIR_FRONT = 0,  /* -Z (the picture's front, the model standard; +Z before 2026-12-04) */
    CO_SPRITE_DIR_BACK = 1,   /* +Z */
    CO_SPRITE_DIR_RIGHT = 2,  /* -X (the image's right edge, column x+1 side; +X before 2026-12-04) */
    CO_SPRITE_DIR_LEFT = 3,   /* +X */
    CO_SPRITE_DIR_TOP = 4,    /* +Y (towards image row 0) */
    CO_SPRITE_DIR_BOTTOM = 5, /* -Y */
    CO_SPRITE_DIR_COUNT = 6
};

/* Array ids for co_sprite_mesh_array (see the table above). */
enum {
    CO_SPRITE_A_POSITIONS = 0,
    CO_SPRITE_A_UVS = 1,
    CO_SPRITE_A_NORMALS = 2,
    CO_SPRITE_A_INDICES = 3,
    CO_SPRITE_A_TRI_FACE_IDS = 4,
    CO_SPRITE_A_QUAD_DIRS = 5,
    CO_SPRITE_A_QUAD_TEXELS = 6,
    CO_SPRITE_A_PICTURE = 7,
    CO_SPRITE_A_COUNT = 8
};

typedef struct co_sprite_mesh_params {
    float pixel_size_x;      /* X extent of one texel column, > 0 */
    float pixel_size_y;      /* Y extent of one texel row, > 0 */
    float depth;             /* Z thickness, > 0 */
    float origin_x;          /* X of the image's left edge (seen from the front; columns run toward -X) */
    float origin_y;          /* Y of the image's bottom edge */
    float center_z;          /* the mid plane: front at center_z - depth/2, back at center_z + depth/2 */
    int32_t alpha_threshold; /* opaque = alpha >= alpha_threshold, 0 .. 256 */
    int32_t flags;           /* CO_SPRITE_MESH_* */
} co_sprite_mesh_params;

typedef struct co_sprite_mesh_info {
    int32_t width;
    int32_t height;
    int32_t opaque_pixels;
    int32_t quad_count;     /* Q */
    int32_t vertex_count;   /* 4Q */
    int32_t triangle_count; /* 2Q */
    int32_t dir_quads[6];   /* quads per CO_SPRITE_DIR_* */
    float bounds_min[3];    /* axis-aligned bounds of every vertex (= the union of the opaque pixels' voxels); */
    float bounds_max[3];    /* zeros when empty */
} co_sprite_mesh_info;

/* Defaults: pixel size 1 x 1, depth 1, origin (0, 0), center_z 0, alpha_threshold 10, flags 0 (merge). CO_ERR_ARG
 * for a NULL out. */
int32_t co_sprite_mesh_default_params(co_sprite_mesh_params* out);

/* Builds the mesh of a width x height ARGB sprite (see INPUT / LAYOUT / QUADS). params NULL = the defaults. argb may be
 * NULL only when width x height is 0. NULL on error: CO_ERR_ARG for negative sizes, a NULL argb, non-finite or
 * non-positive sizes, an alpha_threshold outside 0 .. 256, unknown flags; CO_ERR_RANGE beyond
 * CO_SPRITE_MESH_MAX_PIXELS (co_last_error says which). */
co_sprite_mesh* co_sprite_mesh_build(const uint32_t* argb, int32_t width, int32_t height,
                                     const co_sprite_mesh_params* params);

typedef struct co_sprite_transition {
    const uint32_t* from;  /* ARGB, as co_sprite_mesh_build's */
    const uint32_t* to;
    int32_t from_width, from_height;
    int32_t to_width, to_height;
    const float* starts;   /* when each texel of the canvas begins to turn, row by row, 0 .. 1 - length */
    float length;          /* how long each takes, > 0 .. 1; at 1 all have turned */
    int32_t reserved;      /* 0 */
} co_sprite_transition;    /* 48 bytes */

/* The mesh and picture of a transition (see TRANSITIONS); params lay out the canvas. Errors as co_sprite_mesh_build's,
 * and CO_ERR_ARG for null starts, or a time out of range. */
co_sprite_mesh* co_sprite_mesh_build_transition(const co_sprite_transition* transition,
                                                const co_sprite_mesh_params* params);

void co_sprite_mesh_destroy(co_sprite_mesh* m);

/* Where a width x height sprite lies when it is centred as Open Mason's items are: sets origin_x and origin_y from the
 * pixel sizes, half a texel off the middle toward the picture's top left, `right` toward its right and `up` upwards. */
int32_t co_sprite_mesh_centre(co_sprite_mesh_params* params, int32_t width, int32_t height, float right, float up);

/* The .omo of a mesh, with the picture it was built from (a transition's: its PICTURE) as the PNG `png`: the mesh as it is,
 * every quad a face that shows the texels it lies on, one material (id CO_SPRITE_MATERIAL, the file CO_SPRITE_MATERIAL_FILE)
 * in the given render layer ("OPAQUE", "CUTOUT", "TRANSLUCENT"; the mesh is cut out already, so opaque will do). A name
 * that is null or blank becomes "sprite". NULL on error. */
#define CO_SPRITE_MATERIAL 1
#define CO_SPRITE_MATERIAL_FILE "material_1.png"
co_bytes* co_sprite_mesh_write(const co_sprite_mesh* m, const char* name, const char* render_layer, const uint8_t* png,
                               int64_t png_size);

int32_t co_sprite_mesh_info_get(const co_sprite_mesh* m, co_sprite_mesh_info* out);

/* Element count of an array and *out_data (may be NULL) borrowing it; -1 for a NULL handle or an unknown `which`.
 * An empty mesh returns 0 and a NULL pointer. */
int64_t co_sprite_mesh_array(const co_sprite_mesh* m, int32_t which, const void** out_data);

#ifdef __cplusplus
}
#endif
