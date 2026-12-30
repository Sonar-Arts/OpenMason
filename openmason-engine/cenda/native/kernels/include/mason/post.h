/* Mason post chain (mpo_*, OpenMason #219): the HDR target a host draws its scene into, and the way from there to the screen.
 * Consumed by Java via FFM (com.openmason.engine.rendering.postfx).
 *
 *  1. CAMERA: a lens's projection, with TAA's sub-pixel jitter and without; the reprojection between two frames. No GL.
 *  2. TARGETS for passes of the host's own: a framebuffer with a colour and maybe a depth texture, and a triangle that covers
 *     the screen.
 *  3. THE CHAIN. A frame:
 *         mpo_jitter            the offset to draw the scene with (0, 0 without TAA)
 *         mpo_begin_frame       binds the scene target and clears it with the host's clear values
 *         ...                   the host draws; round the draws that write ambient light, mpo_ambient_capture
 *         mpo_ambient_occlusion before anything reads the scene back
 *         mpo_end_frame         god rays into the scene; its depth to the display framebuffer; TAA, bloom, the tone curve,
 *                               grading and anti-aliasing onto it
 *     The effects are the post stack of cenda/render.h, which the chain owns: mpo_stack gives it for cx_post_set_settings,
 *     cx_post_set_lut and cx_post_texture.
 *
 * GL state. mpo_begin_frame leaves the scene target bound with its viewport. mpo_end_frame leaves what an overlay expects
 * after a world: framebuffer 0 and its viewport, depth test on (GL_LESS), depth writes on, blending off, no program, no
 * vertex array, unit 0 active, units 0 .. 2 without a 2D texture. mpo_target_bind leaves its framebuffer and viewport,
 * mpo_triangle_draw no vertex array. The rest restores what it changes. The state guard (mason/gl_state.h) checks it.
 *
 * Contract notes:
 *  - Lives in libcenda_kernels with its OWN handshake (mpo_abi_version). GL 3.3 from cx_gl_load; GL thread only.
 *  - Matrices are column-major.
 *  - int32_t functions return MPO_OK (or a documented positive value) or MPO_ERR_*; mpo_last_error, per thread, then says why.
 */
#pragma once

#include <stdint.h>

#include "cenda/render.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MPO_ABI_VERSION 1

enum { MPO_OK = 0, MPO_ERR_ARG = -1, MPO_ERR_GL = -2 };

int32_t mpo_abi_version(void);
const char* mpo_last_error(void);

/* ---- 1. Camera ---------------------------------------------------------------------------------- */

#define MPO_NEAR 0.1f

typedef struct mpo_lens {
    int32_t width; /* of the view, pixels; > 0 */
    int32_t height;
    float fov_deg;   /* vertical; kept within 10 .. 120, 70 for a NaN */
    float far_plane; /* > MPO_NEAR; may be infinity */
    float jitter[2]; /* NDC, from mpo_jitter */
} mpo_lens;

/* The lens's perspective projection without the jitter, and translate(jitter, 0) x that. Writes the angle it used back. */
int32_t mpo_projection(mpo_lens* lens, float unjittered[16], float jittered[16]);

typedef struct mpo_camera {
    float projection[16]; /* without the jitter */
    float view[16];
    double origin[3]; /* the world position of the space of `view` */
} mpo_camera;

/* From `current`'s clip space to `previous`'s (cx_post_frame.reprojection). Returns 1, or 0 when `current` has no inverse. */
int32_t mpo_reprojection(const mpo_camera* previous, const mpo_camera* current, float out[16]);

/* ---- 2. Targets --------------------------------------------------------------------------------- */

typedef struct mpo_target mpo_target;

/* color_format: a sized GL colour format. Sampled linearly and clamped; the depth texture (24 bits) to the nearest. Sizes
 * under 1 count as 1. */
mpo_target* mpo_target_create(int32_t width, int32_t height, uint32_t color_format, int32_t with_depth);
void mpo_target_destroy(mpo_target* target);
/* New textures and framebuffer, unless the size is the same or not positive. */
int32_t mpo_target_resize(mpo_target* target, int32_t width, int32_t height);
void mpo_target_bind(const mpo_target* target);

typedef struct mpo_target_state {
    uint32_t framebuffer;
    uint32_t color; /* textures */
    uint32_t depth; /* 0 without one */
    int32_t width;
    int32_t height;
} mpo_target_state;

int32_t mpo_target_get(const mpo_target* target, mpo_target_state* out);

typedef struct mpo_triangle mpo_triangle;

/* (-1, -1), (3, -1), (-1, 3) at attribute 0, as /shaders/postfx/fullscreen.vert takes it. */
mpo_triangle* mpo_triangle_create(void);
void mpo_triangle_destroy(mpo_triangle* triangle);
void mpo_triangle_draw(const mpo_triangle* triangle);

/* ---- 3. The chain ------------------------------------------------------------------------------- */

typedef struct mpo_sources {
    cx_post_sources post;
    const char* god_rays_occlusion; /* postfx/godrays_occlusion.frag */
    const char* god_rays_blur;      /* postfx/godrays_blur.frag */
} mpo_sources;

typedef struct mpo_chain mpo_chain;

mpo_chain* mpo_create(int32_t width, int32_t height, const mpo_sources* sources);
void mpo_destroy(mpo_chain* chain);
/* The effects: the chain's own, gone with it. */
cx_post* mpo_stack(mpo_chain* chain);
/* The scene target (GL_R11F_G11F_B10F and depth). Another one after mpo_resize. */
const mpo_target* mpo_scene(const mpo_chain* chain);

/* Sizes that are not positive (a minimised window) change nothing. */
int32_t mpo_resize(mpo_chain* chain, int32_t width, int32_t height);
/* The next frame has no past (a cut, a teleport, a new world). One in which the origin moves over 128 has none either. */
void mpo_reset_history(mpo_chain* chain);

int32_t mpo_jitter(mpo_chain* chain, float out[2]);
int32_t mpo_begin_frame(mpo_chain* chain);
int32_t mpo_ambient_capture(mpo_chain* chain, int32_t on);
/* `projection`: the scene's. Nothing happens while ambient occlusion is off. */
int32_t mpo_ambient_occlusion(mpo_chain* chain, const float projection[16]);

typedef struct mpo_frame {
    mpo_camera camera;       /* for TAA, read when has_camera */
    float view[16];          /* for the god rays: the scene's, ... */
    float projection[16];    /* ... with its jitter */
    float sun_direction[3];  /* toward the sun, unit */
    float sun_color[3];      /* brightest channel 1 */
    float god_rays;          /* 0 .. 1; none up to 0.001 */
    uint32_t transmittance;  /* a texture whose alpha is how much of the sky's light reaches the eye; 0: all of it */
    float exposure;          /* as cx_post_frame */
    float night_adaptation;
    int32_t has_camera;      /* 0: the next frame has no past */
    int32_t reserved;        /* 0 */
} mpo_frame;

/* Returns 1 instead of MPO_OK the one time it finds that the driver does not copy the scene's depth to the display
 * framebuffer (another depth format): overlays do not see it from then on. */
int32_t mpo_end_frame(mpo_chain* chain, const mpo_frame* frame);

#ifdef __cplusplus
}
#endif
