/* Mason volume inputs (mvi_*, OpenMason #185): what a volumetric medium (cenda/render.h cx_volume_*) is made
 * from, consumed by Java via FFM (com.openmason.engine.rendering.volume).
 *
 *  1. NOISE. Tileable volumes a medium's body is carved from: Perlin-Worley shape noise, Worley detail
 *     noise, 2D curl noise. The same bytes on every machine.
 *
 *  2. STREAMED MAPS. A window of an endless grid of cells, kept on one or more textures of the same size
 *     and addressed toroidally (texel = cell modulo size), so moving it writes only the cells it has not
 *     had before. The host supplies cells: it asks what is missing, writes them into the memory it is
 *     handed, and uploads. Either strip by strip (mvi_map_move) or, for hosts whose cells come in tiles
 *     that may not be ready yet, tile by tile (mvi_map_tiles). A map that never moves is a texture to be
 *     refilled whole: mvi_map_move to (0, 0) with `refill`.
 *
 *  3. COLUMN CACHES. Whatever a medium's columns cost to resolve, resolved once a frame on camera-centred
 *     grids instead of once a sample. The column is the host's GLSL (contract:
 *     /shaders/volume/volume_columns.frag); grids, targets, mips and what is due when are this side's.
 *     Grids lie side by side in every target, `texels` wide each.
 *
 * GL state: every call puts back what it changes.
 *
 * Contract notes: lives in libcenda_kernels with its OWN handshake (mvi_abi_version); GL from cx_gl_load.
 * GL thread only, except the noise functions that fill host memory. int32_t functions return MVI_OK (or a
 * documented non-negative value) or MVI_ERR_*, mvi_last_error says why. */
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MVI_ABI_VERSION 1

enum { MVI_OK = 0, MVI_ERR_ARG = -1, MVI_ERR_STATE = -2, MVI_ERR_GL = -3 };

/* Texture formats. The host writes bytes for the first two, floats for the others. */
enum { MVI_R8 = 0, MVI_RGBA8 = 1, MVI_R16F = 2, MVI_RG16F = 3, MVI_RGB16F = 4, MVI_RGBA16F = 5 };

int32_t mvi_abi_version(void);
const char* mvi_last_error(void);

/* ---- Noise ---------------------------------------------------------------------------------- */

#define MVI_NOISE_MAX_SIZE 256
#define MVI_CURL_MAX_SIZE 2048

/* size^3 texels of 2 bytes, x fastest: Perlin noise with Worley cells pressed into it, 4 cells a side
 * (billows) in the first and 2 (turrets) in the second. Each channel fills the byte range. */
int32_t mvi_noise_shape(int32_t size, uint8_t* out);
/* size^3 bytes: three octaves of Worley noise. */
int32_t mvi_noise_detail(int32_t size, uint8_t* out);
/* size^2 (x, z) pairs, the longest of length 1: a field without sources or sinks. */
int32_t mvi_noise_curl(int32_t size, float* out);

typedef struct mvi_noise mvi_noise;

typedef struct mvi_noise_info {
    uint32_t shape;    /* 3D, RG8, mipmapped, repeating */
    uint32_t detail;   /* 3D, R8, mipmapped, repeating */
    uint32_t curl;     /* 2D, RG16F, repeating */
    float detail_mean; /* 0 .. 1: what the detail noise's coarsest mip settles to */
    int64_t gpu_bytes;
} mvi_noise_info;

/* The three as textures; their sizes in texels a side. */
mvi_noise* mvi_noise_create(int32_t shape_size, int32_t detail_size, int32_t curl_size);
int32_t mvi_noise_get(const mvi_noise* noise, mvi_noise_info* out);
void mvi_noise_destroy(mvi_noise* noise);

/* ---- Streamed maps -------------------------------------------------------------------------- */

#define MVI_MAP_TEXTURES 4
#define MVI_MAP_FILLS 2

typedef struct mvi_map_desc {
    int32_t width, height; /* cells */
    int32_t texture_count;
    int32_t formats[MVI_MAP_TEXTURES];
    int32_t tile;          /* cells a side of a tile, dividing both sizes; 0 = no tiles */
    int32_t clamp;         /* 1 = clamped to the edge, for a map that never moves; 0 = repeating */
    int32_t reserved;
} mvi_map_desc;

/* Cells to write: data[i] is texture i's part, width * height cells without gaps, x fastest. */
typedef struct mvi_fill {
    int64_t x, z;
    int32_t width, height;
    void* data[MVI_MAP_TEXTURES];
} mvi_fill;

typedef struct mvi_map mvi_map;

/* Zero-filled, linearly filtered. */
mvi_map* mvi_map_create(const mvi_map_desc* desc);
void mvi_map_destroy(mvi_map* map);
int32_t mvi_map_textures(const mvi_map* map, uint32_t out[MVI_MAP_TEXTURES]);
int64_t mvi_map_gpu_bytes(const mvi_map* map);

/* Moves the window's lowest cell to (x, z): what it now covers and did not before, at most MVI_MAP_FILLS
 * rectangles (`refill`: all of it). Returns how many; write them and call mvi_map_upload. Until then the map
 * stays where it was, so a host that gives up half way loses nothing. */
int32_t mvi_map_move(mvi_map* map, int64_t x, int64_t z, int32_t refill, mvi_fill out[MVI_MAP_FILLS]);

/* The tiles within `radius` of tile (x, z) that the map does not hold, row by row, as (x, z, stale) in
 * out[3 * i]; stale = the tile's place holds another one's cells. Returns how many. */
int32_t mvi_map_tiles(const mvi_map* map, int64_t x, int64_t z, int32_t radius, int64_t* out, int32_t capacity);
/* The memory to write one tile into; then mvi_map_upload. */
int32_t mvi_map_tile(mvi_map* map, int64_t x, int64_t z, mvi_fill* out);
/* Tile (x, z) is not ready: its place is zeroed if another tile holds it. */
int32_t mvi_map_tile_missing(mvi_map* map, int64_t x, int64_t z);
/* Zeroes every place that holds a tile. */
int32_t mvi_map_clear_tiles(mvi_map* map);

/* Uploads what the last mvi_map_move or mvi_map_tile handed out. */
int32_t mvi_map_upload(mvi_map* map);

/* ---- Column caches -------------------------------------------------------------------------- */

#define MVI_COLUMN_GRIDS 4
#define MVI_COLUMN_PASSES 4
#define MVI_COLUMN_TARGETS 8
#define MVI_COLUMN_OUTPUTS 4 /* targets of one pass */

typedef struct mvi_column_grid {
    float texel;   /* blocks */
    int32_t snap;  /* its corner moves in steps of this many texels */
    int32_t every; /* drawn again every so many frames, and whenever it moves */
} mvi_column_grid;

typedef struct mvi_column_target {
    int32_t pass;
    int32_t format;
    int32_t max_level; /* mip levels built after its pass, beyond the first; 0 = none */
    int32_t unit;      /* texture unit the passes after its own find it on; -1 = they do not read it */
} mvi_column_target;

typedef struct mvi_columns_desc {
    const char* vert;           /* /shaders/postfx/fullscreen.vert */
    const char* frag;           /* /shaders/volume/volume_columns.frag */
    const char* const* modules; /* the host's volColumn, one per pass, #include lines resolved */
    const mvi_column_target* targets; /* by pass; a pass' k-th target takes the module's k-th output */
    const mvi_column_grid* grids;
    int32_t pass_count;
    int32_t target_count;
    int32_t grid_count;
    int32_t texels;             /* a side of every grid */
} mvi_columns_desc;

typedef struct mvi_columns mvi_columns;

mvi_columns* mvi_columns_create(const mvi_columns_desc* desc);
void mvi_columns_destroy(mvi_columns* columns);
/* GL program names by pass, for the host to set its module's uniforms on; returns how many. */
int32_t mvi_columns_programs(const mvi_columns* columns, uint32_t* out, int32_t capacity);
/* GL texture names by target; returns how many. */
int32_t mvi_columns_textures(const mvi_columns* columns, uint32_t* out, int32_t capacity);
int64_t mvi_columns_gpu_bytes(const mvi_columns* columns);

/* Centres the grids for this frame. Coordinates are measured from `origin` (world blocks), which may differ
 * from frame to frame. corners: the (x, z) of every grid's texel (0, 0), for the host's uniforms. Returns
 * the grids mvi_columns_draw will draw, bit i = grid i. */
int32_t mvi_columns_place(mvi_columns* columns, const int64_t origin[3], float center_x, float center_z,
                          float* corners);
/* Draws them, pass by pass, with the uniforms the host has set. Once per mvi_columns_place. */
int32_t mvi_columns_draw(mvi_columns* columns);

#ifdef __cplusplus
}
#endif
