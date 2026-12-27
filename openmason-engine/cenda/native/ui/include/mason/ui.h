/*
 * The native UI runtime (mui_*, OpenMason #5): documents on screen. Part of libmason_paint.
 *
 * Structured data crosses in the CL value encoding (cenda/lua_host.h): one value in, one value out. Calls that a host
 * makes every frame have their own functions; everything else is an operation of mui_call.
 *
 * Errors: functions return MUI_OK / a negative MUI_ERR_*, or NULL, and mui_last_error says why (per thread). No
 * exception crosses this ABI in either direction. Threading: an instance belongs to one thread.
 */
#pragma once

#include <stdint.h>

#if defined(_WIN32)
#  if defined(MASON_PAINT_BUILD)
#    define MUI_API __declspec(dllexport)
#  else
#    define MUI_API __declspec(dllimport)
#  endif
#else
#  define MUI_API __attribute__((visibility("default")))
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define MUI_ABI_VERSION 2

enum { MUI_OK = 0, MUI_ERR_ARG = -1, MUI_ERR_STATE = -2 };

typedef struct mui_instance mui_instance;

/* What the runtime asks its host. */
enum {
    MUI_HOST_COMPONENT = 1,   /* dependency id -> document value, or nil */
    MUI_HOST_STYLESHEET = 2,  /* dependency id -> sheet value, or nil */
    MUI_HOST_SPRITE_PIVOT = 3 /* asset reference -> [x, y] in 0..1, or nil */
};
typedef struct mui_host {
    void* user;
    /* Answers `op`: writes an encoded value it keeps alive until the next call and returns its length, 0 for nil. */
    int64_t (*ask)(void* user, int32_t op, const uint8_t* in, int64_t in_len, const uint8_t** out);
    /* The size of a measured element's content; modes: 0 undefined, 1 exactly, 2 at most. */
    void (*measure)(void* user, const char* key, float width, int32_t width_mode, float height, int32_t height_mode,
                    float scale, float out[2]);
    float (*baseline)(void* user, const char* key, float width, float height, float scale);
} mui_host;

MUI_API int32_t mui_abi_version(void);
MUI_API const char* mui_last_error(void);

/* setup: {document: {id, kind, document, styles, animations, stateMachines}, widgets: {widgets, aliases}, theme: [sheets], pixelGrid}. The host
 * struct is copied. */
MUI_API mui_instance* mui_open(const uint8_t* setup, int64_t length, const mui_host* host);
MUI_API void mui_close(mui_instance* ui);

/* One host frame: mui_frame, then mui_layout, then painting.
 * Time passes: input timers and the ui clock, which animations and transitions follow. */
MUI_API int32_t mui_frame(mui_instance* ui, double seconds);
/* Styles, layout and placement at this viewport and scale. */
MUI_API int32_t mui_layout(mui_instance* ui, float width, float height, float ui_scale, float pixel_ratio);

/* Operations of mui_call: argument -> result. */
enum {
    MUI_OP_DUMP = 1,      /* nil -> [{key, type, values, customs, layout, rect, bounds, scroll}]: every element, for tests */
    MUI_OP_DIAGNOSTICS,   /* nil -> [[severity, code, element, message]] */
    MUI_OP_HIT,           /* [x, y] -> element key, or nil */
    MUI_OP_WRITE,         /* [key, target ("prop:x", "style:x", "class:x"), value] -> accepted? */
    MUI_OP_STATE,         /* [key, state, on] -> nil */
    MUI_OP_SCROLL,        /* [key, x, y] -> nil */
    MUI_OP_POINTER        /* [x, y] or nil (outside) -> nil */
};
/* *out stays valid until the next call on the instance. Returns its length, or a negative MUI_ERR_*. */
MUI_API int64_t mui_call(mui_instance* ui, int32_t op, const uint8_t* in, int64_t in_len, const uint8_t** out);

#ifdef __cplusplus
}
#endif
