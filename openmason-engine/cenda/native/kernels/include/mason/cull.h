/* Mason GPU culling (mcl_*): which of a region's meshes the GPU draws, decided on the GPU. Used by the terrain
 * pass (mason/terrain.h) and, via FFM, by its GL tests.
 *
 * A REGION is one shared vertex + index buffer holding many meshes. The host describes each mesh with a
 * 48-byte record; a compute kernel writes one DrawElementsIndirectCommand per record (a culled mesh is
 * a command with no instances) and one glMultiDrawElementsIndirect draws the region.
 *
 *  - Frustum pass (shadows): mcl_begin_pass, then for the regions mcl_cull, mcl_end_cull, mcl_draw,
 *    mcl_end_draw.
 *  - Camera pass with Hi-Z occlusion, two such rounds: mcl_begin_early draws what was visible last
 *    frame; mcl_build_hiz reduces the depth it left into a pyramid; mcl_begin_late tests every mesh in
 *    the frustum against that pyramid - same frame, same matrix - and draws the visible ones the
 *    first round missed. The last frame only decides what is drawn EARLY, so nothing ever pops.
 *
 * Coordinates: boxes are region-local, a region's `origin` is relative to the camera's render origin
 * and planes and matrices are render-space, so the tests are exact at any world coordinate. Depth is
 * GL's default ([0, 1], LESS, cleared to 1) and single-sampled.
 *
 * GL state: everything a call changes is put back, except that the storage buffers 0 .. 4 and the generic
 * storage, copy and indirect-draw bindings end at 0, and mcl_end_draw leaves vertex array 0.
 *
 * Contract notes: lives in libcenda_kernels with its OWN handshake (mcl_abi_version); GL 4.3 from
 * cx_gl_load; GL thread only except the pure functions at the end. int32_t functions return MCL_OK (or a
 * documented non-negative value) or MCL_ERR_*, mcl_last_error says why.
 */
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MCL_ABI_VERSION 1

enum { MCL_OK = 0, MCL_ERR_ARG = -1, MCL_ERR_STATE = -2, MCL_ERR_GL = -3 };

/* One mesh of a region (48 bytes, std430). */
typedef struct mcl_mesh {
    float min[4]; /* region-local box, xyz */
    float max[4];
    uint32_t index_count;
    uint32_t first_index;
    int32_t base_vertex;
    uint32_t flags; /* bit 0: enabled (a disabled mesh keeps its place and is not drawn) */
} mcl_mesh;

/* Counters of one camera pass, a few frames old; frame -1 = none yet. */
typedef struct mcl_stats {
    int64_t frame;
    int32_t early_drawn;
    int32_t tested;
    int32_t occluded;
    int32_t late_drawn;
} mcl_stats;

typedef struct mcl_culler mcl_culler;
typedef struct mcl_region mcl_region;
typedef struct mcl_pyramid mcl_pyramid;

int32_t mcl_abi_version(void);
const char* mcl_last_error(void);

/* ---- The culler (GL) ------------------------------------------------------------------------ */

mcl_culler* mcl_create(void);
void mcl_destroy(mcl_culler* culler);

/* What the culler remembers of a region between frames. Destroy it with the region. */
mcl_region* mcl_region_create(void);
void mcl_region_destroy(mcl_region* region);
/* out: the GL buffer and byte offset of its last commands, and the GL buffer of its history (tests). */
int32_t mcl_region_info(const mcl_region* region, int64_t out[3]);

/* Occlusion on or off (on at first), from the next mcl_begin_early. Off, the early round is a plain
 * frustum pass and the late one draws nothing. mcl_hiz: 1 when on and its kernels were accepted. */
int32_t mcl_set_hiz(mcl_culler* culler, int32_t on);
int32_t mcl_hiz(const mcl_culler* culler);

/* Six planes, 24 floats: a.x + b.y + c.z + d >= 0 inside. */
int32_t mcl_begin_pass(mcl_culler* culler, const float planes[24]);
int32_t mcl_begin_early(mcl_culler* culler, const float planes[24]);
int32_t mcl_begin_late(mcl_culler* culler);

/* The pyramid, between the rounds: from the depth inside (x, y, w, h) of `framebuffer` (0 = the
 * default one), copied first, or straight from a depth texture. */
int32_t mcl_build_hiz(mcl_culler* culler, uint32_t framebuffer, int32_t x, int32_t y, int32_t w, int32_t h,
                      const float view_projection[16]);
int32_t mcl_build_hiz_texture(mcl_culler* culler, uint32_t depth, int32_t w, int32_t h,
                              const float view_projection[16]);

/* Culls a region of `count` meshes. `list_version` changes whenever the list does (its history then no
 * longer applies). Returns how many commands mcl_draw will submit. */
int32_t mcl_cull(mcl_culler* culler, mcl_region* region, const mcl_mesh* meshes, int32_t count,
                 int32_t list_version, const float origin[3]);
/* All regions of the round are culled: the host's program is bound again, the kernels' buffers are not. */
int32_t mcl_end_cull(mcl_culler* culler);
/* Before the first mcl_draw of a round, for a host that changes GL state between its draws and puts it back before
 * mcl_end_draw. Optional. */
int32_t mcl_begin_draw(mcl_culler* culler);

/* Draws the region with the vertex array the host has bound; `index_type` as GL takes it. */
int32_t mcl_draw(mcl_culler* culler, const mcl_region* region, uint32_t index_type);
/* All regions of the round are drawn: vertex array 0 and no indirect buffer are bound. */
int32_t mcl_end_draw(mcl_culler* culler);

int32_t mcl_stats_of(mcl_culler* culler, mcl_stats* out);
/* Commands the current or last camera pass dispatched in its early and late round. */
int32_t mcl_commands(const mcl_culler* culler, int32_t out[2]);
/* Bytes of the culler's command ring. */
int64_t mcl_gpu_bytes(const mcl_culler* culler);

/* The culler's own pyramid, NULL until occlusion first ran. Do not destroy it. */
mcl_pyramid* mcl_culler_pyramid(mcl_culler* culler);

/* ---- The pyramid on its own (GL) ------------------------------------------------------------- */

/* Level 0 is half the viewport; each texel holds the FARTHEST depth of the pixels it covers; the
 * levels follow each other in one buffer of floats down to 1 x 1. */
mcl_pyramid* mcl_pyramid_create(void);
void mcl_pyramid_destroy(mcl_pyramid* pyramid);
int32_t mcl_pyramid_framebuffer(mcl_pyramid* pyramid, uint32_t framebuffer, int32_t x, int32_t y, int32_t w,
                                int32_t h, const float view_projection[16]);
int32_t mcl_pyramid_texture(mcl_pyramid* pyramid, uint32_t depth, int32_t w, int32_t h,
                            const float view_projection[16]);
int32_t mcl_pyramid_invalidate(mcl_pyramid* pyramid);
/* out: 1 when built and not invalidated, width, height, levels, GL buffer. */
int32_t mcl_pyramid_info(const mcl_pyramid* pyramid, int32_t out[5]);

/* ---- The same rules on the CPU (no GL, any thread) -------------------------------------------- */

int32_t mcl_level_count(int32_t w, int32_t h);
int32_t mcl_level_edge(int32_t pixels, int32_t level);
int64_t mcl_level_offset(int32_t w, int32_t h, int32_t level);
/* The whole pyramid of a w x h depth image (row 0 = bottom) into `out`, which holds
 * mcl_level_offset(w, h, mcl_level_count(w, h)) floats. */
int32_t mcl_reduce(const float* depth, int32_t w, int32_t h, float* out);
int32_t mcl_occluded(const float* pyramid, int32_t w, int32_t h, const float view_projection[16],
                     const float origin[3], const float min[3], const float max[3]);
int32_t mcl_box_visible(const float planes[24], const float origin[3], const float min[3], const float max[3]);
/* The sized depth format a same-format copy needs. */
int32_t mcl_depth_format(int32_t bits, int32_t is_float, int32_t stencil);

/* GL-free: a kernel's GLSL ("frustum", "early", "late", "reduce", "seed"), NULL for another name. */
const char* mcl_kernel_source(const char* name);

#ifdef __cplusplus
}
#endif
