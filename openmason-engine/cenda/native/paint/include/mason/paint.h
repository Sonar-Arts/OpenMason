/*
 * MasonPaint (mp_*): Open Mason's native painting library, Skia behind a C ABI (OpenMason #4).
 *
 * Its own shared library, libmason_paint, loaded only by hosts that paint (the UI runtime, the editor):
 * Skia and its font stack stay out of the engine's core native library, so servers and headless tools
 * never load them. Skia is the exact build Skija links (cmake/MasonSkia.cmake), which is what lets native
 * painting match the Java raster reference pixel for pixel.
 *
 * Surfaces
 *  - RASTER: 8-bit premultiplied N32 (Skia's native 32-bit order for the platform: BGRA on Linux and
 *    Windows, RGBA on macOS; mp_surface_info says which), untagged (no colour space), the
 *    surface every Masonry raster baseline was recorded on. Skia's CPU rasterizer does not anti-alias
 *    RGBA and BGRA surfaces bit-identically, so the format is part of the contract.
 *  - GL: wraps a framebuffer of the context current on the calling thread as RGBA8 / sRGB with an 8-bit
 *    stencil, as the Java GL renderer does. mp_gl_context_create resolves every entry point through the
 *    host's proc-address function, so the context need not be the system's default GL.
 *
 * System libraries on Linux: GL and EGL (FreeType is built in), which Skija's own library needs too.
 *
 * Errors: functions return MP_OK / a negative MP_ERR_* (or NULL where documented) and mp_last_error says
 * why (per thread). No exception crosses this ABI. Threading: a surface or GL context belongs to one
 * thread at a time; GL calls only on the thread whose context is current.
 */
#pragma once

#include <stdint.h>

#if defined(_WIN32)
#  if defined(MASON_PAINT_BUILD)
#    define MP_API __declspec(dllexport)
#  else
#    define MP_API __declspec(dllimport)
#  endif
#else
#  define MP_API __attribute__((visibility("default")))
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define MP_ABI_VERSION 1

enum {
    MP_OK = 0,
    MP_ERR_ARG = -1,    /* null handle, bad size, bad pointer */
    MP_ERR_FORMAT = -2, /* bytes that are not a picture this Skia reads */
    MP_ERR_GL = -3,     /* no usable GL context, or Skia could not wrap the framebuffer */
    MP_ERR_STATE = -4   /* allocation or an internal Skia failure */
};

typedef struct mp_surface mp_surface;
typedef struct mp_gl_context mp_gl_context;

MP_API int32_t mp_abi_version(void);
/* The calling thread's last error message ("" when none). */
MP_API const char* mp_last_error(void);
/* Skia's milestone (SK_MILESTONE), e.g. 143; must equal the milestone of the Skija the host runs. */
MP_API int32_t mp_skia_milestone(void);
/* The pinned Skia build, e.g. "m143-da51f0d60e-5". */
MP_API const char* mp_skia_release(void);

/* --- Surfaces ---------------------------------------------------------------------------------------- */

/* A width x height raster surface, cleared to transparent. NULL on a non-positive or oversized size. */
MP_API mp_surface* mp_raster_create(int32_t width, int32_t height);
MP_API void mp_surface_destroy(mp_surface* surface);
/* Any output may be NULL. bgra = 1 when a raster pixel is stored B, G, R, A; row_bytes is 0 for GL. */
MP_API int32_t mp_surface_info(const mp_surface* surface, int32_t* width, int32_t* height, int32_t* row_bytes,
                               int32_t* bgra);
/* Fills the whole surface with an unpremultiplied 0xAARRGGBB colour, replacing what was there. */
MP_API int32_t mp_surface_clear(mp_surface* surface, uint32_t argb);
/* Plays a serialized picture (SkPicture::serialize / Skija Picture.serializeToData, same milestone) at the
 * origin. Typefaces embedded in the picture are rebuilt from their font data. MP_ERR_FORMAT when the
 * bytes are not a picture. */
MP_API int32_t mp_surface_draw_picture(mp_surface* surface, const uint8_t* skp, int64_t size);
/* Submits pending GL work (a no-op for a raster surface). */
MP_API int32_t mp_surface_flush(mp_surface* surface);
/* Copies the pixels, top row first, 4 bytes each, premultiplied, in N32 order (see mp_surface_info bgra;
 * a GL surface is read back in the same layout). Returns the bytes written (width * height * 4), or
 * MP_ERR_ARG when capacity is smaller. */
MP_API int64_t mp_surface_read_pixels(mp_surface* surface, uint8_t* out, int64_t capacity);

/* --- GL ---------------------------------------------------------------------------------------------- */

/* GLFW's glfwGetProcAddress shape. */
typedef void (*mp_gl_proc)(void);
typedef mp_gl_proc (*mp_gl_get_proc)(const char* name);

/* A Skia GPU context over the GL context current on this thread. NULL (MP_ERR_GL) when Skia cannot use it. */
MP_API mp_gl_context* mp_gl_context_create(mp_gl_get_proc get_proc);
/* Destroy its surfaces first, with the GL context current. */
MP_API void mp_gl_context_destroy(mp_gl_context* context);
/* Tells Skia the host changed GL state behind its back (call before painting after foreign GL calls). */
MP_API int32_t mp_gl_context_reset(mp_gl_context* context);
/* Wraps framebuffer `framebuffer` (0 = the window) of width x height; top_left = 0 for GL's own
 * bottom-left origin. NULL when Skia cannot wrap it. */
MP_API mp_surface* mp_gl_surface_wrap(mp_gl_context* context, int32_t width, int32_t height, uint32_t framebuffer,
                                      int32_t top_left);

#ifdef __cplusplus
}
#endif
