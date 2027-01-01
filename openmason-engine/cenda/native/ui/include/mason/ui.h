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

#define MUI_ABI_VERSION 5

enum { MUI_OK = 0, MUI_ERR_ARG = -1, MUI_ERR_STATE = -2 };

typedef struct mui_instance mui_instance;
struct mp_surface; /* mason/paint.h */

/* What the runtime asks its host, by name: one value in, one value out. The host writes an encoded value it keeps
 * alive until the next question and returns its length, 0 for nil. Questions it does not know are nil too.
 *
 *   read path                              -> bytes, or {failed}                     (documents of mui_open_document)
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

/* setup: {document: {id, kind, document, styles, animations, stateMachines, scripts,
 * scriptDependencies, graphs, uiApi}, widgets: {widgets, aliases} (left out: the engine's and the game's), theme:
 * [sheets], pixelGrid, hostMeasures}. The host struct is copied. */
MUI_API mui_instance* mui_open(const uint8_t* setup, int64_t length, const mui_host* host);
MUI_API void mui_close(mui_instance* ui);

/* --- A game's documents --------------------------------------------------------------------------------------------
 *
 * A document that was imported: read, exported by the editor's own export, ready to run. It never changes; any thread. */
typedef struct mui_document mui_document;
typedef int64_t (*mui_ask)(void* user, const char* question, const uint8_t* in, int64_t in_len, const uint8_t** out);

/* The widgets of the game's own, for the whole program and before its documents: {widgets: [{type, version, acceptsChildren, measured,
 * description, properties: [{name, type, default, description, keywords}], role}], aliases: {bare old name: type}}. */
MUI_API int32_t mui_set_widgets(const uint8_t* in, int64_t in_len);
/* Of a name in a theme or document. 1: a theme can use it for something of its own, 2: it is a widget of the engine. */
MUI_API int32_t mui_name_kind(const char* name);
/* What a developer should read, a line at a time from any thread: level 0 info, 1 warning, 2 error. Null: standard error. */
MUI_API void mui_set_log(void (*log)(void* user, int32_t level, const char* line), void* user);

/* setup: {path, name, id} of a screen in the game's content, {bytes} of an .omui or .sbui, or {json}, its parts as text ({manifest, document,
 * styles: {id: sheet}, scripts: {id: source}, ...}; what the manifest leaves out is that of a new document), with
 *   {content: {folder, containers: [{extension, texture, manifest}]}, exported: as a game ships it (a screen always is) or as its author's}
 * `ask` answers "read" path -> the bytes, nil: not there, {failed}; only while this call runs.
 * *report, until the thread's next call: {id, findings: [[severity, code, entry, pointer, message]]}. NULL: refused, and *report is
 * {what, findings, missing: there is no such file}, or empty for a mistake of the caller (mui_last_error). */
MUI_API mui_document* mui_document_load(const uint8_t* setup, int64_t length, mui_ask ask, void* user, const uint8_t** report, int64_t* report_length);
MUI_API void mui_document_release(mui_document* document); /* instances of it keep what they need */
/* Whether a host (as mui_open_document has it) can run it: every finding, not only the errors. The report's length. */
MUI_API int64_t mui_document_check(mui_document* document, const uint8_t* offer, int64_t length, mui_ask ask, void* user, const uint8_t** report);

/* An instance that finds its components, sheets, pictures, fonts, scripts and graphs itself. Its host is asked "read" for them, and
 * neither "component", "stylesheet", "image", "typeface", "sprite_pivot", "script" nor "graphs".
 * setup: {offer: refuse the document unless the host has what it needs (left out: run it anyway), hud: it runs in every frame of the game,
 * trustDerived: the compiled graphs of the export are the game's own}. An offer: the address of a mud_host (mason/ui_data.h), or
 * {uiApi, layoutSemantics, hostApis, providers, roots: {name: {contract}}}.
 * NULL: *report is {id, findings} of what was refused, else empty (mui_last_error). */
MUI_API mui_instance* mui_open_document(mui_document* document, const uint8_t* setup, int64_t length, const mui_host* host, const uint8_t** report,
                                        int64_t* report_length);
/* Another version in place: elements keep their state by key, code-behind its globals. Nothing changes when the host cannot run it:
 * then the report's length ({id, findings}); 0: done. */
MUI_API int64_t mui_replace_document(mui_instance* ui, mui_document* document, const uint8_t* offer, int64_t length, const uint8_t** report);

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
