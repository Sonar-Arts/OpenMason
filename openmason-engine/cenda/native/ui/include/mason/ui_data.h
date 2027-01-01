/*
 * A game's data and actions for its UI documents (mud_*, OpenMason #220). Part of libmason_paint.
 *
 * A mud_host offers data roots, each over a mud_source, and actions; documents connect to it with mui_call "bind_host"
 * [its address] (mason/ui.h) and hear of every change without another call. docs/ui-program/ui-data-binding.md has the
 * rules, native/ui/src/host_data.hpp the implementation.
 *
 * Structured data crosses in the CL value encoding (mason/lua_host.h). Errors: functions return MUD_OK / a negative
 * MUD_ERR_*, or NULL, and mud_last_error says why (per thread). No exception crosses this ABI in either direction.
 * Threading: UI thread, but for mud_post, mud_post_task and mud_type_problem, which any thread may call.
 */
#pragma once

#include <stdint.h>

#if defined(_WIN32)
#  if defined(MASON_PAINT_BUILD)
#    define MUD_API __declspec(dllexport)
#  else
#    define MUD_API __declspec(dllimport)
#  endif
#else
#  define MUD_API __attribute__((visibility("default")))
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define MUD_ABI_VERSION 1

/* ARG: something does not fit or is taken; STATE: not now, or not on this thread; RANGE: no such index. */
enum { MUD_OK = 0, MUD_ERR_ARG = -1, MUD_ERR_STATE = -2, MUD_ERR_RANGE = -3 };

typedef struct mud_host mud_host;
typedef struct mud_source mud_source;

/* What a host is asked, by name: one value in, one value out. Whoever answers keeps the encoded answer alive until the
 * thread's next question and returns its length, 0 for nil. "thread" and "log" come on any thread.
 *
 *   start {call, document, action, args, element, origin, generation}  -> nil while the handler still runs ("complete" follows),
 *                                              {ok: result}, {failed: text, message}, {threw: text, message}
 *   cancel call                             -> the texts of its hooks' failures, or nil
 *   validate {root, path, value, draft}     -> what is wrong with the edit, or nil
 *   run task                                -- it was posted with mud_post_task
 *   log ["ERROR" | "WARNING", line]
 *   thread                                  -> the calling thread's name */
typedef int64_t (*mud_ask)(void* user, const char* question, const uint8_t* in, int64_t in_len, const uint8_t** out);

MUD_API int32_t mud_abi_version(void);
MUD_API const char* mud_last_error(void);

MUD_API mud_host* mud_open(mud_ask ask, void* user);
/* Nothing is asked afterwards. Documents that are still connected see the last state. */
MUD_API void mud_close(mud_host* host);
/* Runs what was posted since the last time, on the UI thread, once a frame. The thread that calls it first is the UI
 * thread: from then on changes on any other one are refused. Returns how many tasks and posts that were. */
MUD_API int32_t mud_drain(mud_host* host);
MUD_API int32_t mud_post_task(mud_host* host, int64_t task);
/* By name with an array of arguments:
 *   root [name, source's address, contract, version, commit action | nil],  action [id, contract version, description],
 *   offer [contract, version],  provider [id, version]
 *   complete [call, outcome],  advance_epoch [reason]
 *   describe -> {uiApi, layoutSemantics, hostApis, providers, roots, actions}
 * An action's description: {contract, since, params, result, reentrancy: "reject" | "cancel" | "parallel", cancellable}. *out stays
 * valid until the next call on the host. Returns its length, or a negative MUD_ERR_*. */
MUD_API int64_t mud_call(mud_host* host, const char* operation, const uint8_t* in, int64_t in_len, const uint8_t** out);

/* A cell, or a collection: [type, state], [type of a list with an identity]. A type is "int", "int?" (takes null), "any",
 * {fields: {name: type}, nullable} or {item: type, identity, nullable}; a state {ready: value}, "loading", "missing" or {failed: message}. */
MUD_API mud_source* mud_source_open(const uint8_t* in, int64_t in_len);
MUD_API void mud_source_close(mud_source* source); /* a host it is registered with keeps what is behind it */
/* Replaces the state; of a collection {ready: all items}, which are compared with the ones it has. The same bytes again
 * cost a comparison. */
MUD_API int32_t mud_set(mud_source* source, const uint8_t* state, int64_t length);
/* Any thread: the same at the next drain. The last one counts, and a change on the UI thread supersedes it. */
MUD_API int32_t mud_post(mud_source* source, const uint8_t* state, int64_t length);
/* ["insert", index | nil: at the end, item], ["update", item], ["remove", identity], ["move", from, to].
 * 0: there was nothing to remove; else 1. */
MUD_API int32_t mud_edit(mud_source* source, const uint8_t* change, int64_t length);
/* Its state now, until the next call for it. */
MUD_API int64_t mud_state(mud_source* source, const uint8_t** out);
/* The items of a collection, also until the next call: while it is failed, the last good ones. */
MUD_API int64_t mud_items(mud_source* source, const uint8_t** out);
/* How many documents watch it. */
MUD_API int32_t mud_observers(const mud_source* source);

/* [type, value] -> what is wrong with the value, or nil. *out stays valid until the thread's next call of this. */
MUD_API int64_t mud_type_problem(const uint8_t* in, int64_t in_len, const uint8_t** out);

#ifdef __cplusplus
}
#endif
