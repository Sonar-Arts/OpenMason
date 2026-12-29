/* Mason scene files (msn_*): the .omsc codec for hosts that are not C++ (OpenMason #207). Consumed by Java via FFM
 * (com.openmason.engine.format.omsc). The format and its rules: libomformat's omformat/omsc.hpp.
 *
 * The manifest crosses as its JSON. What msn_manifest gives has every member filled in and its references checked, so a host copies it
 * and decides nothing. The models' bytes cross as they are.
 *
 * READING:  msn_read, then msn_manifest, msn_model for each model, msn_warning until it gives NULL.
 * WRITING:  msn_create with a manifest whose model ids may be anything, msn_set_model for each of them, msn_write. The ids in the file
 *           are made from the bytes there, and models with the same bytes become one.
 *
 * THREADS. A scene is used by one thread at a time. What a function points to belongs to the scene, until it changes or goes.
 * Strings are UTF-8. msn_last_error is the calling thread's. */
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MSN_ABI_VERSION 1

typedef struct msn_scene msn_scene;

int32_t msn_abi_version(void);
const char* msn_last_error(void);

/* NULL when it is no scene: not an archive, without a manifest, or with one that contradicts itself. */
msn_scene* msn_read(const void* archive, int64_t size);
msn_scene* msn_create(const char* manifest);
void msn_destroy(msn_scene* scene);

const char* msn_manifest(msn_scene* scene);
/* The bytes of the .omo with this id, or NULL when the archive has none. */
const void* msn_model(const msn_scene* scene, const char* id, int64_t* size);
/* What was wrong with the file and is no reason not to open it. NULL behind the last. */
const char* msn_warning(const msn_scene* scene, int32_t index);

/* 0, or -1. */
int32_t msn_set_model(msn_scene* scene, const char* id, const void* bytes, int64_t size);
/* The archive, or NULL. A model without bytes is listed as the manifest has it. */
const void* msn_write(msn_scene* scene, int64_t* size);

#ifdef __cplusplus
}
#endif
