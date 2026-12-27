/*
 * The native UI runtime (mui_*, OpenMason #5): documents on screen. Part of libmason_paint.
 *
 * Structured data crosses in the CL value encoding (mason/lua_host.h): one value in, one value out. Calls that a host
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

#define MUI_ABI_VERSION 3

enum { MUI_OK = 0, MUI_ERR_ARG = -1, MUI_ERR_STATE = -2 };

typedef struct mui_instance mui_instance;
struct mp_surface; /* mason/paint.h */

/* What the runtime asks its host, by name: one value in, one value out. The host writes an encoded value it keeps
 * alive until the next question and returns its length, 0 for nil. Questions it does not know are nil too.
 *
 *   component id, stylesheet id            -> the document / the sheet
 *   image [component, ref]                 -> {texture: mp_object address, regions}   (ui_sprite.hpp, Picture)
 *   typeface [component, ref]              -> mp_object address
 *   sprite_pivot ref                       -> [x, y] in 0..1
 *   measure [el, w, mode, h, mode, scale]  -> [w, h];  baseline [el, w, h, scale] -> y   (only with hostMeasures)
 *   draw, prepare [kind, name, el, rect, scale, color, shadow] -> nil done, "unknown", [problem]
 *   event {handler, type, ...}             -> {stop, stopNow, prevent, accept, payload, failed}
 *   dismissed [popup, reason], animation [listener, token, signal, event], eligible el
 *   matches [pattern, text]                -> yes?, or the pattern's problem;  copy text;  paste -> text
 *   script id -> source;  graphs document id -> [{id, lua, problems}]
 *   sound [id, options], navigate [target, arguments] -> known?, request_close, script_log [level, line]
 *   root, action, state, unobserve, validate, start, cancel                             (data.hpp, DataHost)
 *   settled [call, state, result, error], watched [watch, state, changes]               (calls and watches of its own)
 *   converter name -> {result, back};  convert [name, back, value] -> {value} | {failed}
 */
typedef struct mui_host {
    void* user;
    int64_t (*ask)(void* user, const char* question, const uint8_t* in, int64_t in_len, const uint8_t** out);
} mui_host;

MUI_API int32_t mui_abi_version(void);
MUI_API const char* mui_last_error(void);
/* Why Lua source does not compile ("chunk:line: message"), valid until the next call; NULL when it does. */
MUI_API const char* mui_script_error(const char* source, int64_t length, const char* chunk);

/* setup: {document: {id, kind, document, styles, animations, stateMachines, scripts,
 * scriptDependencies, graphs, uiApi}, widgets: {widgets, aliases}, theme:
 * [sheets], pixelGrid, hostMeasures}. The host struct is copied. */
MUI_API mui_instance* mui_open(const uint8_t* setup, int64_t length, const mui_host* host);
MUI_API void mui_close(mui_instance* ui);

/* One host frame is these four, in this order.
 * UI time passes, which animations, transitions and scripts follow. Input has its own clock: "input_tick". */
MUI_API int32_t mui_frame(mui_instance* ui, double seconds);
/* Styles, layout and placement at this viewport and scale. */
MUI_API int32_t mui_layout(mui_instance* ui, float width, float height, float ui_scale, float pixel_ratio);
/* Draw providers do their GL work, before the frame's surface is begun. */
MUI_API int32_t mui_prepare(mui_instance* ui);
/* tooltip_scale: the host's UI scale; the document may be laid out at another. */
MUI_API int32_t mui_paint(mui_instance* ui, struct mp_surface* surface, float tooltip_scale);

/* Everything else, by name with an array of arguments; src/ui_abi.cpp (native/paint) lists the operations. Elements
 * are numbers, handed out by the operations that return them. *out stays valid until the next call on the instance.
 * Returns its length, or a negative MUI_ERR_*. */
MUI_API int64_t mui_call(mui_instance* ui, const char* operation, const uint8_t* in, int64_t in_len, const uint8_t** out);

#ifdef __cplusplus
}
#endif
