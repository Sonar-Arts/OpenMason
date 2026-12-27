/* Mason debug draw (mdd_*, OpenMason #188): lines, boxes, spheres, frusta and wire models a host wants to see in its
 * world, drawn by one pass. A game and the editor viewports share it. Consumed by Java via FFM
 * (com.openmason.engine.rendering.debug).
 *
 *  1. BUFFERS (mdd_buffer, no GL): shapes in world space, each with a colour, a width, how long it stays and whether
 *     the scene hides it. Every shape but a model is lines.
 *  2. THE PASS (mdd_pass): draws a buffer into the bound framebuffer. All of its lines are one upload and one draw call,
 *     whatever their colours, widths and depth tests; each wire model is drawn by the model pass (mason/model_draw.h).
 *
 * A frame: add shapes, mdd_draw in every view that shows them, mdd_advance once.
 *
 * Coordinates are doubles in world space; a view has an origin, and only what is relative to it goes to the GPU, so a
 * shape that stays keeps its place when the origin moves.
 *
 * Lines cover the pixels GL_LINES of their width covers (each end on its own pixel row or column), so a width works
 * where GL's own wide lines do not. A line without length is a square of its width: a point.
 *
 * Shaders. The host passes the pass's GLSL; the engine's is in /shaders/debug/ (lines.vert, lines.frag).
 * Attributes, one of each a line: 0 start vec3, 1 end vec3, 2 colour vec4 (unorm8), 3 width float in pixels, negative
 * for a line that shows through everything.
 *
 * GL state. mdd_draw restores all it changes, but leaves no generic buffer bound and, with wire models, what mmd_draw_flat
 * leaves. It writes no depth. The state guard (mason/gl_state.h) checks it.
 *
 * Contract notes:
 *  - Lives in libcenda_kernels with its OWN handshake (mdd_abi_version). GL 3.3 from cx_gl_load.
 *  - A buffer may be filled from any thread, while another draws it. The pass is for the GL thread; mdd_model and
 *    mdd_draw belong on the thread that owns the models.
 *  - Data passed in is copied before a call returns.
 *  - int32_t functions return MDD_OK (or a documented non-negative value) or MDD_ERR_*; mdd_last_error, per thread, then
 *    says why. A refused shape adds nothing.
 */
#pragma once

#include <stdint.h>

#include "mason/model_draw.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MDD_ABI_VERSION 1

enum { MDD_OK = 0, MDD_ERR_ARG = -1, MDD_ERR_FULL = -2, MDD_ERR_GL = -3, MDD_ERR_MEMORY = -4 };

/* Lines a buffer holds at most. */
#define MDD_MAX_LINES 1048576

int32_t mdd_abi_version(void);
const char* mdd_last_error(void);

/* ---- 1. Buffers -------------------------------------------------------------------------------- */

typedef struct mdd_buffer mdd_buffer;

mdd_buffer* mdd_buffer_create(void);
void mdd_buffer_destroy(mdd_buffer* buffer);

enum { MDD_THROUGH = 1 /* seen through everything; otherwise the depth test hides it */ };

typedef struct mdd_style {
    float color[4]; /* 0 .. 1, not premultiplied */
    float width;    /* pixels, > 0 */
    float seconds;  /* how long it stays; 0: until the next mdd_advance; infinity: until mdd_clear */
    uint32_t flags; /* MDD_THROUGH */
    int32_t reserved; /* 0 */
} mdd_style;

/* 6 doubles a line. */
int32_t mdd_lines(mdd_buffer* buffer, const double* ends, int32_t lines, const mdd_style* style);
/* A line from each point to the next, and with `closed` from the last to the first. Under two points: nothing. */
int32_t mdd_path(mdd_buffer* buffer, const double* points, int32_t count, int32_t closed, const mdd_style* style);
/* Squares of style->width pixels. */
int32_t mdd_points(mdd_buffer* buffer, const double* points, int32_t count, const mdd_style* style);
/* The 12 edges of an axis-aligned box. */
int32_t mdd_box(mdd_buffer* buffer, const double low[3], const double high[3], const mdd_style* style);
/* A circle around `normal` (any length but 0). */
int32_t mdd_circle(mdd_buffer* buffer, const double center[3], const float normal[3], double radius, const mdd_style* style);
/* Its three axis-aligned great circles. */
int32_t mdd_sphere(mdd_buffer* buffer, const double center[3], double radius, const mdd_style* style);
/* What a camera sees: the 12 edges of its volume. `origin`: what the matrix takes positions relative to, as in mdd_view. */
int32_t mdd_frustum(mdd_buffer* buffer, const float view_projection[16], const double origin[3], const mdd_style* style);

/* The edges of a model in the pose of `draw` (its materials, light, looks and flags are not read), whose matrices are
 * relative to `origin`. Only style->color and MDD_THROUGH count. It stays until the next mdd_advance (style->seconds must
 * be 0), and until then its mesh and plan must live. */
int32_t mdd_model(mdd_buffer* buffer, const mmd_draw* draw, const double origin[3], const mdd_style* style);

/* Ends a frame `seconds` long: what mdd_draw has shown grows older by it, and what has had its time goes. What was added
 * since the last mdd_draw stays, so that each shape is seen at least once. */
int32_t mdd_advance(mdd_buffer* buffer, float seconds);
int32_t mdd_clear(mdd_buffer* buffer);

/* What the buffer holds; either may be NULL. */
int32_t mdd_count(const mdd_buffer* buffer, int32_t* lines, int32_t* models);

/* ---- 2. The pass ------------------------------------------------------------------------------- */

typedef struct mdd_pass mdd_pass;

/* GL. NULL when the program does not build; mdd_last_error has the log. */
mdd_pass* mdd_pass_create(const char* vertex, const char* fragment);
void mdd_pass_destroy(mdd_pass* pass);

typedef struct mdd_view {
    float view[16]; /* of positions relative to `origin` */
    float projection[16];
    double origin[3];
} mdd_view;

/* Models first, then lines over them, in the order they were added; blended into the bound framebuffer's viewport.
 * `models` draws the wire models; NULL leaves them out. Returns the draw calls. */
int32_t mdd_draw(mdd_pass* pass, mdd_buffer* buffer, const mdd_view* view, mmd_pass* models);

#ifdef __cplusplus
}
#endif
