/*
 * UI documents as files (mua_*, OpenMason #201): reading, checking, upgrading and writing .omui and .sbui archives, the
 * assets they use, export, behaviour graphs, host contracts. Part of libmason_paint. The runtime is mason/ui.h.
 *
 * One call, by name, with an array of arguments; structured data crosses in the CL value encoding (mason/lua_host.h),
 * bytes as strings. The operations are listed where they are defined, *_ops.cpp in native/ui_author/src.
 */
#pragma once

#include <stdint.h>

#if defined(_WIN32)
#  if defined(MASON_PAINT_BUILD)
#    define MUA_API __declspec(dllexport)
#  else
#    define MUA_API __declspec(dllimport)
#  endif
#else
#  define MUA_API __attribute__((visibility("default")))
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define MUA_ABI_VERSION 1

enum { MUA_OK = 0, MUA_ERR_ARG = -1, MUA_ERR_STATE = -2, MUA_ERR_FORMAT = -3 };

/* What an operation asks its caller while it runs: one value in, one value out, which the caller keeps alive until the
 * next question. Returns its length, 0 for nil. The caller may start another operation from here.
 *
 *   find [source, id, kind, hint]  -> {bytes, location}, nil: not there, {failed}   (assets, by the source's index)
 *                                     where only the content's identity counts, {location, sha256} will do
 *   texture_size bytes             -> [w, h], for texture containers only the caller can read
 */
typedef int64_t (*mua_ask)(void* user, const char* question, const uint8_t* in, int64_t in_len, const uint8_t** out);

MUA_API int32_t mua_abi_version(void);
MUA_API const char* mua_last_error(void); /* why this thread's last call failed */

/* Returns the length of the answer at *out, which stays until the thread's next call, or a negative MUA_ERR_*.
 * MUA_ERR_FORMAT: a document was refused; *out is {what, findings: [[severity, code, entry, pointer, message]]} and
 * mua_last_length its length. Threading: any thread; operations share nothing. */
MUA_API int64_t mua_call(const char* operation, const uint8_t* in, int64_t in_len, mua_ask ask, void* user, const uint8_t** out);
MUA_API int64_t mua_last_length(void);

#ifdef __cplusplus
}
#endif
