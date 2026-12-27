/* Mason tile array (mta_*, OpenMason #189): the texture array a voxel world's faces are drawn from. Images go in, equal
 * ones share a layer, and a table says which layer each block's face has. Consumed by Java via FFM
 * (com.openmason.engine.voxel.tiles).
 *
 * A fill: mta_begin; mta_image / mta_image_rgba for every image; mta_layer for the ones that are used; mta_faces and
 * mta_authored for every block; mta_commit. Until the commit, and if anything fails before or in it, the last committed
 * fill stays in use, in the texture and in the table. A later fill goes into the same GL texture.
 *
 *  - LAYERS are numbered in the order mta_layer first sees their content, so the same calls give the same numbers.
 *    Layer 0 is what a face without a layer gets: a host puts its error tile there.
 *  - IMAGES are scaled to the tile by the nearest texel at each pixel's centre.
 *  - FACES. A block has six sides, 0 .. 5 in the host's order. A shaped model has more faces than that, under ids of its
 *    own ("authored"), each with a layer. A block's named states can have their own of both.
 *
 * GL state: mta_commit puts back what it changes.
 *
 * Contract notes:
 *  - Lives in libcenda_kernels with its OWN handshake (mta_abi_version). GL 3.3 from cx_gl_load.
 *  - mta_layer_of and mta_layer_of_authored may be called from any thread at any time; they answer from the last
 *    commit. Everything else is for one thread, mta_commit and mta_destroy for the GL thread.
 *  - Data passed in is copied before a call returns.
 *  - int32_t functions return MTA_OK (or a documented non-negative value) or MTA_ERR_*; mta_last_error, per thread, then
 *    says why.
 */
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MTA_ABI_VERSION 1

enum {
    MTA_OK = 0,
    MTA_ERR_ARG = -1,
    MTA_ERR_IMAGE = -2, /* bytes that are no PNG or JPEG, or broken */
    MTA_ERR_FULL = -3,  /* more layers than the GL or a layer number allows */
    MTA_ERR_GL = -4,
    MTA_ERR_MEMORY = -5
};

#define MTA_MAX_TILE 1024
#define MTA_MAX_LAYERS 65536
#define MTA_MAX_BLOCK 65535

int32_t mta_abi_version(void);
const char* mta_last_error(void);

typedef struct mta_tiles mta_tiles;

/* tile_size: pixels a side of every layer, 1 .. MTA_MAX_TILE. No GL yet. */
mta_tiles* mta_create(int32_t tile_size);
void mta_destroy(mta_tiles* tiles);

/* ---- Filling ----------------------------------------------------------------------------------- */

/* Starts a fill, dropping one that was not committed. */
int32_t mta_begin(mta_tiles* tiles);

/* An encoded image (PNG or JPEG). Returns its number in this fill. */
int32_t mta_image(mta_tiles* tiles, const uint8_t* bytes, int64_t size);
/* width x height pixels, R G B A bytes, top row first. */
int32_t mta_image_rgba(mta_tiles* tiles, const uint8_t* rgba, int32_t width, int32_t height);

enum { MTA_UNIQUE = 1 /* a layer of its own, which no equal image gets either */ };

/* The layer of an image, made on first use. */
int32_t mta_layer(mta_tiles* tiles, int32_t image, uint32_t flags);

/* The layers of a block's sides; a negative one is not set. `state` NULL: the block itself. */
int32_t mta_faces(mta_tiles* tiles, int32_t block, const char* state, const int32_t layers[6]);
/* The layers of authored face ids. An id given twice keeps the last one. */
int32_t mta_authored(mta_tiles* tiles, int32_t block, const char* state, const int32_t* faces, const int32_t* layers,
                     int32_t count);

enum { MTA_NO_TEXTURE = 1 /* the table and mta_pixels only; needs no GL */ };

/* Uploads the layers with their mips and puts the table in use. Returns 1 when a block of the last commit is gone or has
 * other layers now, so what was built from them is out of date; otherwise 0. */
int32_t mta_commit(mta_tiles* tiles, uint32_t flags);

/* ---- The last commit ---------------------------------------------------------------------------- */

/* The layer of a block's side: the state's if it has one, else the block's, else 0. */
int32_t mta_layer_of(const mta_tiles* tiles, int32_t block, const char* state, int32_t face);
/* The layer of an authored face id: from the state's ids if it has any, else from the block's; an id not among them has
 * the layer of `face`, the side it looks to. */
int32_t mta_layer_of_authored(const mta_tiles* tiles, int32_t block, const char* state, int32_t authored, int32_t face);

typedef struct mta_info {
    uint32_t texture;    /* GL_TEXTURE_2D_ARRAY, RGBA8, mipmapped, repeating; 0 before the first upload */
    int32_t layer_count;
    int64_t gpu_bytes;   /* mips included */
} mta_info;

int32_t mta_get(const mta_tiles* tiles, mta_info* out);
/* One layer's pixels: tile_size^2 * 4 bytes, as in mta_image_rgba. */
int32_t mta_pixels(const mta_tiles* tiles, int32_t layer, uint8_t* out);

#ifdef __cplusplus
}
#endif
