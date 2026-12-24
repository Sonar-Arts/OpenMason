/* Mason frame graph (mfg_*): the order of a frame's passes and what they share (OpenMason #132),
 * consumed by Java via FFM (com.openmason.engine.rendering.frame.FrameGraph).
 *
 * The HOST declares its passes by name, in draw order, each with what it READS back from the scene
 * and what it WRITES to it, and draws them itself; the graph owns what lies between them:
 *
 *  1. ORDER AND NAMED POINTS. mfg_add appends a pass; mfg_insert places one before or after a pass
 *     already declared, so another system (a plug-in, a debug view, the post stack) hooks into the
 *     frame without knowing the rest of it. A frame runs its passes in that order; the host skips
 *     the ones that have nothing to do.
 *
 *  2. THE SCENE COPIES. A pass cannot sample the target it draws into, so soft particles, water,
 *     clouds and screen-space fog shade from COPIES of the scene's depth and colour. There is ONE
 *     of each. mfg_scene hands a pass the copies it declared, taking one only when a pass has
 *     written that part of the scene since the last: passes that follow each other without writing
 *     depth share a single depth copy, and a frame in which nobody asks makes none.
 *
 *  3. THE STATE BETWEEN PASSES. Every pass starts from the same documented GL state (the BASELINE
 *     below) whatever the pass before it left behind, so passes can be reordered, skipped and
 *     inserted. The guard (mfg_guard, a debug aid: it reads GL back) names what a pass left
 *     changed, including the one thing the baseline does not reset: sampler objects.
 *
 * The baseline, set by mfg_pass_begin and mfg_frame_end:
 *     framebuffer   the frame's target, draw and read; its viewport; scissor test off
 *     depth         test on, func LESS, writes on; polygon offset fill off
 *     blending      off; func SRC_ALPHA, ONE_MINUS_SRC_ALPHA; equation ADD
 *     colour mask   all on; face culling off
 *     objects       program 0, vertex array 0, active texture unit 0
 *   Texture, buffer and sampler bindings are not touched: hosts keep shared inputs (shadow maps,
 *   block textures, uniform blocks) bound across passes.
 *
 * Contract notes:
 *  - Lives in libcenda_kernels with its OWN handshake (mfg_abi_version).
 *  - GL: functions marked GL use the table cx_gl_load resolved (cenda/render.h) and fail with
 *    MFG_ERR_GL until it has; declaring and querying passes runs without a context.
 *  - Threading: a graph belongs to one thread (the render thread). mfg_last_error is per thread.
 *  - Errors: functions returning int32_t return MFG_OK (or a documented non-negative value) or a
 *    negative MFG_ERR_* code; mfg_last_error then describes the failure, and nothing has changed.
 */
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MFG_ABI_VERSION 1

enum {
    MFG_OK = 0,
    MFG_ERR_ARG = -1,   /* null pointer, an unknown pass, a duplicate name, an undeclared resource */
    MFG_ERR_STATE = -2, /* a call out of order (a pass outside a frame, passes run backwards) */
    MFG_ERR_GL = -3,    /* GL not loaded */
    MFG_ERR_ALLOC = -4  /* out of memory */
};

/* Parts of the scene target, as a bit set. */
enum {
    MFG_SCENE_DEPTH = 1,
    MFG_SCENE_COLOR = 2
};

/* Where mfg_insert puts a pass, relative to its anchor. */
enum {
    MFG_BEFORE = 0,
    MFG_AFTER = 1
};

#define MFG_MAX_NAME 63 /* bytes of a pass name, without the terminator */

typedef struct mfg_graph mfg_graph;

/* MFG_ABI_VERSION of the loaded library. */
int32_t mfg_abi_version(void);

/* Text of the last failure on THIS thread ("" if none). Valid until the next mfg_ call on it. */
const char* mfg_last_error(void);

/* ---- Declaring passes (no GL; not inside a frame) ------------------------------------------- */

/* An empty graph. NULL when out of memory. */
mfg_graph* mfg_create(void);

/* Appends a pass. `name` is UTF-8, 1 .. MFG_MAX_NAME bytes, unique in the graph. `reads` are the
 * scene copies the pass may ask for (mfg_scene), `writes` the parts of the scene it may draw to;
 * both MFG_SCENE_* sets, 0 for none (a pass that only draws offscreen). Returns the pass's id: a
 * non-negative number that stays its own until it is removed. */
int32_t mfg_add(mfg_graph* graph, const char* name, int32_t reads, int32_t writes);

/* As mfg_add, but right before or after (MFG_BEFORE / MFG_AFTER) the pass named `anchor`. Several
 * passes inserted after one anchor therefore run in the reverse of the order they were inserted. */
int32_t mfg_insert(mfg_graph* graph, int32_t where, const char* anchor, const char* name, int32_t reads,
                   int32_t writes);

/* Removes a pass; its id is not used again. */
int32_t mfg_remove(mfg_graph* graph, const char* name);

/* The id of a pass by name, or MFG_ERR_ARG. */
int32_t mfg_find(const mfg_graph* graph, const char* name);

/* Writes the ids in frame order into `out` (up to `capacity`; may be NULL when it is 0) and
 * returns how many passes there are. */
int32_t mfg_order(const mfg_graph* graph, int32_t* out, int32_t capacity);

/* ---- A frame (GL) --------------------------------------------------------------------------- */

/* The target the frame draws into. */
typedef struct mfg_target {
    uint32_t framebuffer; /* 0 = the default framebuffer */
    int32_t viewport[4];  /* x, y, width, height; width and height > 0 */
} mfg_target;

/* Starts a frame: no scene copy is current. */
int32_t mfg_frame_begin(mfg_graph* graph, const mfg_target* target);

/* Starts pass `id`, which must come after every pass already run in this frame, and sets the
 * baseline. The host then draws. */
int32_t mfg_pass_begin(mfg_graph* graph, int32_t id);

/* Inside a pass: the GL names of the scene copies in `wants` (a subset of the pass's reads), as
 * the scene is NOW: out[0] depth, out[1] colour, 0 for one not asked for. A copy is taken only
 * when none is current, so ask before the pass draws into the scene itself. The copies are the
 * viewport's size (texel 0,0 = the viewport's corner), nearest-filtered depth and linear-filtered
 * RGBA16F colour, clamped to the edge; they belong to the graph and keep their contents until
 * the next copy. No GL state is changed. */
int32_t mfg_scene(mfg_graph* graph, int32_t wants, uint32_t out[2]);

/* Ends the pass. `wrote` is what it really drew to, a subset of its declared writes: a pass that
 * found nothing to draw passes 0 and leaves the copies current. */
int32_t mfg_pass_end(mfg_graph* graph, int32_t wrote);

/* Ends the frame (no pass may be open) and sets the baseline for what draws after it. */
int32_t mfg_frame_end(mfg_graph* graph);

/* ---- Diagnostics ---------------------------------------------------------------------------- */

/* The copies taken in this frame so far, or in the last one: out[0] depth, out[1] colour. No GL. */
int32_t mfg_copies(const mfg_graph* graph, int32_t out[2]);

/* Bytes of GPU memory the scene copies hold. 0 for NULL. No GL. */
int64_t mfg_gpu_bytes(const mfg_graph* graph);

/* Turns the state guard on (non-zero) or off, from the next pass. It reads GL state back at both
 * ends of every pass, which stalls the driver's thread: for debugging. */
int32_t mfg_guard(mfg_graph* graph, int32_t enable);

/* With the guard on: what the pass that ended last left different from the baseline, and sampler
 * objects it left on units 0 .. 31 that were not there when it began; items separated by "; ", ""
 * when it left nothing. The program, vertex array and active unit are not listed: every pass is
 * free to leave those. Valid until the next pass ends. "" for NULL. */
const char* mfg_leaks(const mfg_graph* graph);

/* Deletes the scene copies and the graph; needs the context current once a copy was taken. NULL
 * is ignored. */
void mfg_destroy(mfg_graph* graph);

#ifdef __cplusplus
}
#endif
