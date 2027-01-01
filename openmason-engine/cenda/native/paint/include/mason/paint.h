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
 *    stencil, for one frame after another (mp_gl_frame_*). Every entry point is resolved through the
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

#define MP_ABI_VERSION 3

enum {
    MP_OK = 0,
    MP_ERR_ARG = -1,    /* null handle, bad size, bad pointer */
    MP_ERR_FORMAT = -2, /* bytes that are not an image this Skia reads */
    MP_ERR_GL = -3,     /* no usable GL context, or Skia could not wrap the framebuffer */
    MP_ERR_STATE = -4   /* allocation or an internal Skia failure */
};

typedef struct mp_surface mp_surface;
typedef struct mp_gl_context mp_gl_context;

MP_API int32_t mp_abi_version(void);
/* The calling thread's last error message ("" when none). */
MP_API const char* mp_last_error(void);
/* Skia's milestone (SK_MILESTONE), e.g. 145; must equal the milestone of the Skija the host runs. */
MP_API int32_t mp_skia_milestone(void);
/* The pinned Skia build, e.g. "m145-f2bc5d570a". */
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
/* Submits pending GL work (a no-op for a raster surface). */
MP_API int32_t mp_surface_flush(mp_surface* surface);
/* Copies the pixels, top row first, 4 bytes each, premultiplied, in N32 order (see mp_surface_info bgra;
 * a GL surface is read back in the same layout). Returns the bytes written (width * height * 4), or
 * MP_ERR_ARG when capacity is smaller. */
MP_API int64_t mp_surface_read_pixels(mp_surface* surface, uint8_t* out, int64_t capacity);

/* Raster only: the live pixels (N32 premultiplied, row_bytes apart), valid until the surface dies. NULL for GL. */
MP_API void* mp_surface_pixels(mp_surface* surface);
/* Raster only: one pixel as unpremultiplied 0xAARRGGBB; 0 outside the surface or for GL. */
MP_API uint32_t mp_surface_color_at(const mp_surface* surface, int32_t x, int32_t y);

/* --- Objects ------------------------------------------------------------------------------------------
 *
 * Immutable things a drawing refers to: images, typefaces, fonts, paths, shaders, filters, effects. One
 * opaque type, one destructor; a function handed the wrong kind returns MP_ERR_ARG / NULL. An object keeps
 * what it was made from alive, so its sources can be destroyed first. Constructors return NULL on failure
 * (mp_last_error says why). Objects may be destroyed on any thread. */
typedef struct mp_object mp_object;
MP_API void mp_object_destroy(mp_object* object);

/* Pixel formats of image bytes. */
enum { MP_RGBA_PREMUL = 0, MP_RGBA_UNPREMUL = 1, MP_RGBA_OPAQUE = 2, MP_N32_PREMUL = 3, MP_N32_OPAQUE = 4 };
/* tile: 0 clamp, 1 repeat. sampling: 0 nearest, 1 linear. */

/* Copies the pixels. */
MP_API mp_object* mp_image_from_pixels(const uint8_t* pixels, int32_t width, int32_t height, int64_t row_bytes,
                                       int32_t format);
/* A texture file of the engine (.omt): its visible layers over each other. */
MP_API mp_object* mp_image_from_omt(const uint8_t* data, int64_t size);
/* Keeps a copy of the encoded bytes (PNG, JPEG, GIF, WebP) and decodes on first use. */
MP_API mp_object* mp_image_from_encoded(const uint8_t* data, int64_t size);
MP_API int32_t mp_image_size(const mp_object* image, int32_t* width, int32_t* height);
/* Encoded bytes -> tightly packed pixels, straight from the codec: unpremultiplied output is exact, which reading
 * a deferred image back (it decodes premultiplied) is not. With out == NULL only the size is written. */
MP_API int32_t mp_decode_pixels(const uint8_t* data, int64_t size, int32_t format, int32_t* width, int32_t* height,
                                uint8_t* out, int64_t capacity);
/* Frames of an encoded image, 1 for one that does not move; MP_ERR_FORMAT when these are no image. */
MP_API int32_t mp_frame_count(const uint8_t* data, int64_t size);
/* As mp_decode_pixels, one frame with what is left of those before it. millis: how long it is shown; may be NULL. */
MP_API int32_t mp_decode_frame(const uint8_t* data, int64_t size, int32_t frame, int32_t format, int32_t* width, int32_t* height,
                               int32_t* millis, uint8_t* out, int64_t capacity);
/* The image's pixels, tightly packed, in `format`. MP_ERR_ARG when encoded bytes turn out not to decode. */
MP_API int32_t mp_image_read_pixels(const mp_object* image, int32_t format, uint8_t* out, int64_t capacity);

MP_API mp_object* mp_typeface_from_data(const uint8_t* data, int64_t size);

MP_API mp_object* mp_font_create(const mp_object* typeface, float size);
/* Advance width of UTF-8 text. */
MP_API float mp_font_measure(const mp_object* font, const char* utf8, int32_t length);

/* verbs: 'M' x y, 'L' x y, 'Z'; points holds the coordinates in order. */
MP_API mp_object* mp_path_create(const uint8_t* verbs, int32_t verb_count, const float* points, int32_t point_floats);

/* matrix: 9 floats, row-major, or NULL. */
MP_API mp_object* mp_shader_image(const mp_object* image, int32_t tile_x, int32_t tile_y, int32_t sampling,
                                  const float* matrix);
/* Colours are interpolated premultiplied; positions rise from 0 to 1. */
MP_API mp_object* mp_shader_radial(float cx, float cy, float radius, const uint32_t* argb, const float* positions,
                                   int32_t count);
MP_API mp_object* mp_effect_create(const char* sksl, int32_t length);
MP_API int32_t mp_effect_uniform_size(const mp_object* effect);
MP_API mp_object* mp_shader_effect(const mp_object* effect, const uint8_t* uniforms, int32_t size,
                                   const mp_object* child_shader);
/* Multiplies what is drawn by an unpremultiplied colour. */
MP_API mp_object* mp_color_filter_modulate(uint32_t argb);

/* --- Paragraphs ---------------------------------------------------------------------------------------
 *
 * Text that wraps, in several styles, as Skia's text layout does it: shaped, with ligatures, and with the system's
 * fonts for characters the given ones lack. Read from left to right only. */

/* Regular and bold cuts of one family. */
MP_API mp_object* mp_fonts_create(const mp_object* const* typefaces, int32_t count);
typedef struct mp_text_span {
    const char* utf8;
    int32_t length;
    float size;
    uint32_t argb;       /* unpremultiplied */
    uint32_t background; /* behind the letters; 0: none */
    int32_t bold;
} mp_text_span;
/* Laid out for `width`; "\n" ends a line. The first span's size is that of a paragraph without text. */
MP_API mp_object* mp_paragraph_create(const mp_object* fonts, const mp_text_span* spans, int32_t count, float width);
MP_API float mp_paragraph_height(const mp_object* paragraph);

/* --- Drawing ------------------------------------------------------------------------------------------
 *
 * Immediate: each call draws on the surface now, under its current matrix, clip and layers. Bad arguments
 * draw nothing. Paints travel by value; a NULL paint is an opaque black fill (for images: just the image). */
enum { MP_PAINT_AA = 1, MP_PAINT_STROKE = 2, MP_PAINT_CAP_SHIFT = 4, MP_PAINT_JOIN_SHIFT = 6 };
typedef struct mp_paint {
    uint32_t argb;      /* unpremultiplied; its alpha byte is ignored in favour of `alpha` */
    float alpha;        /* 0..1, not quantized to 8 bits */
    float stroke_width;
    uint32_t flags;     /* MP_PAINT_AA | MP_PAINT_STROKE | cap << 4 | join << 6 (butt/round/square, miter/round/bevel) */
    const mp_object* shader;
    const mp_object* color_filter;
} mp_paint;

MP_API int32_t mp_save(mp_surface* s);
/* bounds: 4 floats (l, t, r, b) or NULL for the whole clip. Returns the save count before the call. */
MP_API int32_t mp_save_layer(mp_surface* s, const float* bounds, const mp_paint* paint);
MP_API int32_t mp_save_count(const mp_surface* s);
MP_API void mp_restore_to(mp_surface* s, int32_t count);
MP_API void mp_translate(mp_surface* s, float x, float y);
MP_API void mp_scale(mp_surface* s, float x, float y);
MP_API void mp_rotate(mp_surface* s, float degrees);
MP_API void mp_clip_rect(mp_surface* s, float l, float t, float r, float b, int32_t antialias);
MP_API void mp_clip_rrect(mp_surface* s, const float rect[4], const float radii[4], int32_t antialias);
MP_API void mp_clip_path(mp_surface* s, const mp_object* path, int32_t antialias);
/* The clip in local coordinates (l, t, r, b), empty when everything is clipped. */
MP_API void mp_clip_bounds(const mp_surface* s, float out[4]);

MP_API void mp_draw_rect(mp_surface* s, float l, float t, float r, float b, const mp_paint* paint);
/* radii: top-left, top-right, bottom-right, bottom-left. */
MP_API void mp_draw_rrect(mp_surface* s, const float rect[4], const float radii[4], const mp_paint* paint);
MP_API void mp_draw_circle(mp_surface* s, float cx, float cy, float radius, const mp_paint* paint);
MP_API void mp_draw_line(mp_surface* s, float x0, float y0, float x1, float y1, const mp_paint* paint);
MP_API void mp_draw_arc(mp_surface* s, float l, float t, float r, float b, float start, float sweep, int32_t pie,
                        const mp_paint* paint);
MP_API void mp_draw_path(mp_surface* s, const mp_object* path, const mp_paint* paint);
MP_API void mp_draw_text(mp_surface* s, const char* utf8, int32_t length, float x, float y, const mp_object* font,
                         const mp_paint* paint);
/* Its top left corner at (x, y). */
MP_API void mp_draw_paragraph(mp_surface* s, const mp_object* paragraph, float x, float y);
/* src, dst: l, t, r, b. Sampling never reaches outside src. */
MP_API void mp_draw_image(mp_surface* s, const mp_object* image, const float src[4], const float dst[4],
                          int32_t sampling, const mp_paint* paint);

/* --- Looks --------------------------------------------------------------------------------------------
 *
 * What the engine's own style draws with. box: x, y, width, height. Lengths are device pixels. */

/* The engine's stone surface (its panels and buttons): soft shadows, fill, speckles, bevel, rim. box: x, y, width,
 * height. argb: fill, border, highlight, shadow, drop shadow, dark speckles, light speckles; one without alpha is left out. */
MP_API void mp_draw_stone(mp_surface* s, const float box[4], float radius, const uint32_t argb[7]);
/* The darker, translucent stone frame of a HUD over a 3D scene. accent: a hairline inside its top edge; one without alpha is left out.
 * alpha fades all of it. */
MP_API void mp_draw_hud_frame(mp_surface* s, const float box[4], uint32_t accent, float alpha);
/* Dims a HUD frame that is there but cannot be used now. */
MP_API void mp_draw_hud_veil(mp_surface* s, const float box[4], float amount);

/* The engine's vector symbols, in the order of their names in documents ("chevron-up"). */
enum {
    MP_CHEVRON_UP, MP_CHEVRON_DOWN, MP_CHEVRON_LEFT, MP_CHEVRON_RIGHT, MP_PLUS, MP_MINUS, MP_CROSS, MP_CHECK, MP_GEAR, MP_MAGNIFIER, MP_WARNING,
    MP_INFO, MP_STAR, MP_LOCK, MP_PLAY, MP_PAUSE, MP_ARROW_UP, MP_ARROW_DOWN, MP_ARROW_LEFT, MP_ARROW_RIGHT, MP_HAND_POINT
};
MP_API void mp_draw_symbol(mp_surface* s, int32_t symbol, const float box[4], uint32_t argb);

/* One line of text. Typographic characters the font lacks (dashes, quotes, arrows, ...) are shown as ASCII, here and in the width.
 * align: 0 begins at x, 1 is centred on it, 2 ends there. */
enum {
    MP_TEXT_PLAIN = 0,
    MP_TEXT_HOUSE = 1,   /* a faint pass 2 px and a crisp one 1 px down-right; they fade with the text */
    MP_TEXT_SHADOW = 2,  /* the same in the colour `shadow` */
    MP_TEXT_OUTLINE = 3  /* a dark outline `outline` wide (1 at least), for words over the scene */
};
MP_API void mp_draw_label(mp_surface* s, const char* utf8, int32_t length, float x, float baseline, const mp_object* font, uint32_t argb,
                          int32_t align, int32_t effect, uint32_t shadow, float outline);
MP_API float mp_label_width(const mp_object* font, const char* utf8, int32_t length);

/* A small pill with a text, a dot before it and a dimmer text behind it, all three optional. */
typedef struct mp_badge {
    float x, y, width, height;
    float scale;       /* of text and gaps; `font` has the size font_size * scale */
    float font_size;
    uint32_t fill, ink;
    uint32_t outline;  /* with `outlined`: the colour of rim and text on a dark fill, instead of fill and ink */
    uint32_t dot;      /* one without alpha: none */
    int32_t outlined;
} mp_badge;
/* utf8: the text, directly followed by the one behind it. font: may be NULL, then without texts. */
MP_API void mp_draw_badge(mp_surface* s, const mp_object* font, const mp_badge* badge, const char* utf8, int32_t length, int32_t trailing);
/* Never less than the height. */
MP_API float mp_badge_width(const mp_object* font, const mp_badge* badge, const char* utf8, int32_t length, int32_t trailing);

/* A stone button with its centred text. */
enum { MP_BUTTON_NORMAL = 0, MP_BUTTON_LIT = 1, MP_BUTTON_DISABLED = 2 };
MP_API void mp_draw_button(mp_surface* s, const mp_object* font, const float box[4], float scale, int32_t state, const char* utf8, int32_t length);
/* A label at the left edge and its value at the right one. utf8: the label, directly followed by the value. */
MP_API void mp_draw_stat_row(mp_surface* s, const mp_object* font, const float box[4], float scale, const char* utf8, int32_t label, int32_t value);

/* Tinted edges of a w x h screen, one layer over the other. Nothing inside a layer's inner radius (0 the centre, 1 the middle of an edge), then
 * a smooth rise to its peak alpha just short of the corners. No layer is drawn with more than MP_VIGNETTE_MAX. A colour's own alpha is ignored. */
#define MP_VIGNETTE_MAX 0.45f
MP_API void mp_draw_vignettes(mp_surface* s, float w, float h, const uint32_t* argb, const float* peaks, const float* inner, int32_t count);
/* Scales peaks down together, so that all layers over each other stay under MP_VIGNETTE_MAX, too. */
MP_API void mp_cap_vignettes(float* peaks, int32_t count);

/* Bars at the top and bottom of a w x h screen. amount: 0 hidden, 1 all in; fraction: the share of the height a whole one takes. */
MP_API void mp_draw_letterbox(mp_surface* s, float w, float h, float amount, float fraction, uint32_t argb);
MP_API float mp_letterbox_height(float h, float amount, float fraction);

/* --- GL ---------------------------------------------------------------------------------------------- */

/* GLFW's glfwGetProcAddress shape. */
typedef void (*mp_gl_proc)(void);
typedef mp_gl_proc (*mp_gl_get_proc)(const char* name);

/* The state of the current context: program, vertex array and buffers, framebuffers, viewport, scissor, blending, depth, stencil, masks, polygon
 * mode, pixel store, and the 2D texture and sampler of units 0..15. A host keeps it around GL work of its own that others must not notice. */
typedef struct mp_gl_state mp_gl_state;
/* Looks up the functions for that; mp_gl_context_create does it, too. */
MP_API int32_t mp_gl_load(mp_gl_get_proc get_proc);
MP_API mp_gl_state* mp_gl_state_keep(void);
/* Puts it back and frees it. */
MP_API void mp_gl_state_restore(mp_gl_state* state);

/* Skia over the GL context current on this thread, with its glyphs and pictures. NULL (MP_ERR_GL) when Skia cannot use it. Nothing below
 * leaves GL state changed but the end of a frame, as its target says. report: print what a frame leaves bound (a debug aid). */
MP_API mp_gl_context* mp_gl_context_create(mp_gl_get_proc get_proc, int32_t report);
/* Destroy its frames first, with the GL context current. */
MP_API void mp_gl_context_destroy(mp_gl_context* context);
/* The GL context is already gone: forget every GL object without touching GL. Then destroy frames and context as usual. */
MP_API void mp_gl_context_abandon(mp_gl_context* context);

enum {
    MP_GL_RESTORE = 0,  /* the state before the frame: somebody else owns the pass */
    MP_GL_BASELINE = 1  /* the target's framebuffer and nothing else bound, straight alpha blending, no tests */
};
/* Canvas units are framebuffer pixels, (0, 0) the top left. Colours are RGBA8, sRGB, premultiplied. */
typedef struct mp_gl_target {
    uint32_t framebuffer;  /* 0: the window */
    int32_t width, height;
    int32_t top_left;      /* 0: rows as GL stores them, the lowest first */
    int32_t after;         /* MP_GL_* */
} mp_gl_target;

/* What paints on one target after another. */
typedef struct mp_gl_frame mp_gl_frame;
MP_API mp_gl_frame* mp_gl_frame_create(mp_gl_context* context);
/* Before the framebuffer it painted on last goes. */
MP_API void mp_gl_frame_destroy(mp_gl_frame* frame);
/* The surface to draw on until the end of the frame. It is not cleared. NULL when there is none (a frame is open, Skia cannot wrap the framebuffer). */
MP_API mp_surface* mp_gl_frame_begin(mp_gl_frame* frame, const mp_gl_target* target);
/* Also after drawing failed. */
MP_API int32_t mp_gl_frame_end(mp_gl_frame* frame);

/* Part of a GL_TEXTURE_2D / RGBA8 texture (premultiplied, sRGB) of the host without copying it. It must stay as it is until the frame ends.
 * bottom_left: its first row is the lowest one. src, dst: l, t, r, b. Draws nothing on a raster surface. */
MP_API void mp_draw_gl_texture(mp_surface* s, uint32_t texture, int32_t width, int32_t height, int32_t bottom_left, const float src[4],
                               const float dst[4], int32_t sampling);

#ifdef __cplusplus
}
#endif
