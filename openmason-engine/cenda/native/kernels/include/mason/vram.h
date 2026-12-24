/* Mason VRAM policy (mvr_*): how much GPU memory the engine's mesh arenas start with, how they grow
 * and shrink, and what share of the card they may use. Consumed by Java via FFM
 * (com.openmason.engine.vram.VramPolicy).
 *
 * A budget is a ceiling for accounting (pressure = tracked bytes / budget), not a goal to fill: every
 * number below is the least that loses nothing. The arena sizes were measured on Stonebreak's worlds
 * (its Chunk Footprint Lab and FastLOD ring lab) and are what a cubic voxel world needs.
 *
 * Contract notes: pure functions, any thread, no state; only mvr_detect touches GL. Lives in
 * libcenda_kernels with its OWN handshake (mvr_abi_version).
 */
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MVR_ABI_VERSION 1

/* The pools. A region is one GPU buffer shared by many meshes. */
enum {
    MVR_CUBE_MESH = 0,    /* near terrain regions: 8^3 cubes of 16-byte pulled quads */
    MVR_CUBE_WATER = 1,   /* near water regions */
    MVR_CUBE_STAMP = 2,   /* near regions of blocks that are not cubes */
    MVR_LOD_TERRAIN = 3,  /* far terrain regions */
    MVR_LOD_WATER = 4,    /* far sea sheets */
    MVR_STAGING = 5,      /* the persistent upload ring: its budget IS its size, it has no arena */
    MVR_POOL_COUNT = 6
};

typedef struct mvr_arena {
    int64_t vertex_bytes;  /* first allocation */
    int64_t index_bytes;
    double growth;         /* a full arena multiplies its capacity by this */
    double reserve;        /* .. and keeps this share of slack over what it needs */
    double trim;           /* give memory back when live bytes fall under this share; 0 = never */
    int32_t align;         /* elements, a power of two */
    int32_t sparse;        /* 1 = reserve address space and commit pages (ARB_sparse_buffer) when possible */
} mvr_arena;

typedef struct mvr_budget {
    int64_t device_bytes;  /* what the application may use of the card */
    int64_t soft_bytes;    /* .. less the slice kept free: pressure 1.0 */
    int64_t pool_bytes[MVR_POOL_COUNT];
} mvr_budget;

int32_t mvr_abi_version(void);

/* A pool's arena. 0, or -1 for MVR_STAGING, an unknown pool or a null pointer. */
int32_t mvr_pool_arena(int32_t pool, mvr_arena* out);

/* The policy of an arena created with explicit sizes: plain copy growth, never trimmed. */
int32_t mvr_plain_arena(mvr_arena* out);

/* Budgets for a card with `dedicated_bytes` of memory (<= 0: unknown, the 6 GiB minimum is assumed). */
int32_t mvr_budget_for(int64_t dedicated_bytes, mvr_budget* out);

/* GL. The card's dedicated memory in bytes, 0 when the driver does not say. Leaves no GL error. */
int64_t mvr_detect(void);

/* Capacity (elements) for an arena that must hold `needed` in all: at least capacity * growth and at
 * least needed * (1 + reserve), aligned up. */
int64_t mvr_grown(int64_t needed, int64_t capacity, double growth, double reserve, int32_t align);

/* The same for an arena that grows in place (sparse): nothing is compacted, so the added tail alone
 * must hold the `length` asked for. `grown` = mvr_grown's answer. */
int64_t mvr_grown_in_place(int64_t grown, int64_t capacity, int64_t length, double reserve, int32_t align);

/* Capacity to shrink to, or -1 to leave the arena alone (fraction 0, usage not low enough, or less
 * than a third to win). Never below `initial`. */
int64_t mvr_trimmed(int64_t used, int64_t capacity, int64_t initial, double trim, double reserve, int32_t align);

#ifdef __cplusplus
}
#endif
