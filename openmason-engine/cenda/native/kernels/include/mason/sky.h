/* Mason sky (msk_*, OpenMason #219): draws the sky dome with its sun, moon and stars, from the light the sky model says there
 * is (mason/atmosphere.h, matm_sky_at and matm_sky_veiled). Consumed by Java via FFM (com.openmason.engine.rendering.sky).
 *
 * By day and by night the sky's colours come from the atmosphere's tables (cx_atmosphere_* in cenda/render.h, which the pass
 * owns and redraws each frame); through the golden hour, the sunset and the blue hour the painted sky takes over, by
 * `painted` of the sky state.
 *
 * msk_draw goes first in a frame, into the bound framebuffer, or anywhere that depth is still 1: it passes GL_LEQUAL at the
 * far plane and writes no depth.
 *
 * Shaders. The host passes the GLSL (mason/program.h): the engine's is in /shaders/sky/ and /shaders/postfx/fullscreen.vert.
 *
 * GL state. msk_draw restores what it changes, but leaves no program and no vertex array bound. The state guard
 * (mason/gl_state.h) checks it.
 *
 * Contract notes:
 *  - Lives in libcenda_kernels with its OWN handshake (msk_abi_version). GL 3.3 from cx_gl_load; GL thread only.
 *  - int32_t functions return MSK_OK or MSK_ERR_*; msk_last_error, per thread, then says why.
 */
#pragma once

#include <stdint.h>

#include "mason/atmosphere.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MSK_ABI_VERSION 1

enum { MSK_OK = 0, MSK_ERR_ARG = -1, MSK_ERR_GL = -2 };

int32_t msk_abi_version(void);
const char* msk_last_error(void);

typedef struct msk_sources {
    const char* vertex;             /* sky/sky.vert */
    const char* fragment;           /* sky/sky.frag */
    const char* fullscreen_vertex;  /* postfx/fullscreen.vert, for the atmosphere's tables: */
    const char* transmittance;      /* sky/atmosphere/transmittance_lut.frag */
    const char* multi_scatter;      /* sky/atmosphere/multiscatter_lut.frag */
    const char* sky_view;           /* sky/atmosphere/skyview_lut.frag */
    const uint8_t* moon;            /* the moon's picture, a PNG: alpha is the disc */
    int64_t moon_size;
} msk_sources;

typedef struct msk_sky msk_sky;

/* NULL when a shader does not compile, lacks a uniform the pass sets, or the moon is no picture. */
msk_sky* msk_create(const msk_sources* sources);
void msk_destroy(msk_sky* sky);

typedef struct msk_frame {
    matm_celestial_state celestial; /* where the pole is and how far the sky has turned about it */
    matm_sky_state sky;             /* the same moment's light, veiled by its weather */
    float projection[16];           /* column-major */
    float view[16];
    float eye[3];          /* the camera, in the space of `view` */
    float time;            /* seconds, any origin: the stars' twinkle */
    float view_altitude;   /* the eye's height above the planet's surface, km */
    float aureole;         /* 0 .. 1: how much of the painted aureole round the sun is drawn (0 with bloom off) */
    int32_t tone_mapper;   /* CX_TONEMAPPER_*, the final pass's: painted colours go back through its inverse */
    int32_t reserved;      /* 0 */
} msk_frame;

int32_t msk_draw(msk_sky* sky, const msk_frame* frame);

#ifdef __cplusplus
}
#endif
