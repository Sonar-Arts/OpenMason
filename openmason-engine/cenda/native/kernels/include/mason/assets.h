/* Mason asset registry (mas_*): loading assets by id, sharing them, and reloading them when their
 * files change (OpenMason #133), consumed by Java via FFM (com.openmason.engine.assets.AssetRegistry).
 *
 * The registry owns the BOOKKEEPING of a host's assets: which exist, who holds them, what each was
 * read from and depends on, which must be loaded next and by whom, and when a changed one may
 * replace the old. The HOST owns the values: it opens the files, decodes them and keeps the results
 * (a game's formats and its resource folders never come here). Host threads ask for work; the
 * registry starts none of its own except the file watcher.
 *
 *  1. ASSETS. An asset is a TYPE (registered by the host) and an ID (any text, usually a path).
 *     mas_acquire returns it, one reference more; the first acquire queues its load. At zero
 *     references it is unloaded (MAS_EVENT_DISPOSE), unless acquired again before that.
 *
 *  2. LOADING. A worker takes a job (mas_job_next), or a thread that needs one asset now claims it
 *     (mas_claim), decodes and ends the job (mas_job_end). While loading, the job says what it
 *     reads: mas_job_file, mas_job_list for a folder listing, mas_job_depend for another asset.
 *     mas_job_resolve then waits for that dependency, or hands its load to the asking thread, so any
 *     number of workers (also none) gets through any dependency graph. A cycle is refused.
 *
 *  3. FINISHING. A type with MAS_TYPE_FINISH has a second step for the owner thread (GL uploads):
 *     MAS_EVENT_FINISH asks for it once every dependency is ready, mas_finish_end reports it.
 *     An asset is READY when both steps are done; without a finish step that can be on any thread,
 *     before the owner thread hears of it (MAS_EVENT_READY). So the host puts an asset's FIRST value
 *     in place before it ends the job, and leaves a reloaded one aside until its COMMIT.
 *
 *  4. RELOADING. A changed file (mas_watch, or mas_changed from any other source) makes the assets
 *     that read it stale, and everything that depends on them. They load again together, in
 *     dependency order, while the old values stay in use, and LAND together inside mas_next_event:
 *     COMMIT for each (swap the new value in), RELOADED for each (tell listeners), RETIRE for each
 *     (drop the old value). One that fails to load keeps its old value; what depends on it loads
 *     against that. Changes that arrive meanwhile make the next round.
 *
 * THREADS. mas_next_event, mas_finish_end belong to one thread, the owner. Everything else may be
 * called from any thread; a job's own calls from the thread that runs it. */
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MAS_ABI_VERSION 1

enum {
    MAS_OK = 0,
    MAS_ERR_ARG = -1,    /* null pointer, unknown asset or type, a duplicate type, an empty id */
    MAS_ERR_STATE = -2,  /* a call out of order (ending a job that is not running) */
    MAS_ERR_CYCLE = -3,  /* the dependency would depend on the asset being loaded */
    MAS_ERR_CLOSED = -4, /* mas_shutdown was called */
    MAS_ERR_IO = -5,     /* the folder to watch does not exist */
    MAS_ERR_ALLOC = -6   /* out of memory */
};

/* mas_type_add flags. */
enum {
    MAS_TYPE_FINISH = 1 /* has a finish step on the owner thread */
};

/* What mas_state reports. */
enum {
    MAS_STATE_QUEUED = 0,  /* waiting for a worker; no value yet */
    MAS_STATE_LOADING = 1, /* a thread is loading it; no value yet */
    MAS_STATE_LOADED = 2,  /* decoded, waiting for its dependencies or its finish step */
    MAS_STATE_READY = 3,   /* has a value (also while a newer one is loading) */
    MAS_STATE_FAILED = 4   /* has none: its load failed */
};

/* What mas_job_resolve answers. */
enum {
    MAS_USE_CURRENT = 0, /* use the dependency's current value */
    MAS_USE_STAGED = 1,  /* use the value its last job produced, which has not landed yet */
    MAS_RUN_JOB = 2,     /* its load is now this thread's: run it, end it, resolve again */
    MAS_NO_VALUE = 3     /* it failed to load and has no value */
};

/* What mas_next_event asks of the owner thread. */
enum {
    MAS_EVENT_NONE = 0,
    MAS_EVENT_READY = 1,    /* loaded for the first time */
    MAS_EVENT_FAILED = 2,   /* a load failed (mas_error): drop what its job or finish step produced */
    MAS_EVENT_FINISH = 3,   /* run the finish step on the loaded value, then call mas_finish_end */
    MAS_EVENT_COMMIT = 4,   /* reload: the new value replaces the current one; keep the old */
    MAS_EVENT_RELOADED = 5, /* reload: every new value of this round is in place; tell listeners */
    MAS_EVENT_RETIRE = 6,   /* reload: drop the old value */
    MAS_EVENT_DISPOSE = 7   /* nobody holds it any more: drop its value; the asset is gone */
};

/* mas_changed: what happened to the file. */
enum {
    MAS_FILE_MODIFIED = 0,
    MAS_FILE_CREATED = 1,
    MAS_FILE_DELETED = 2
};

typedef struct mas_registry mas_registry;

typedef struct mas_job {
    int64_t asset;
    int32_t type;
    int32_t reload; /* 1 = the asset is being reloaded, 0 = its first load */
} mas_job;

typedef struct mas_event {
    int32_t kind;     /* MAS_EVENT_* */
    int32_t type;
    int64_t asset;
    int32_t revision; /* of the value the event is about: 1 for the first, one more per reload */
    int32_t more;     /* 1 = part of a landing that is not complete: keep calling, whatever the
                       * host's time budget says, or it would run with half of the assets swapped */
} mas_event;

typedef struct mas_stats {
    int32_t assets;
    int32_t ready;
    int32_t failed;
    int32_t loading;      /* queued, loading or loaded, first loads and reloads */
    int32_t watched;      /* files seen by the watcher */
    int32_t reserved;
    int64_t reloads;      /* rounds landed */
    int64_t reloaded;     /* assets replaced by them */
} mas_stats;

/* MAS_ABI_VERSION of the loaded library. */
int32_t mas_abi_version(void);

/* Text of the last failure on THIS thread ("" if none). Valid until the next mas_ call on it. */
const char* mas_last_error(void);

/* ---- Lifetime ------------------------------------------------------------------------------- */

/* An empty registry. NULL when out of memory. */
mas_registry* mas_create(void);

/* Stops the watcher and wakes every waiting thread: their calls, and later ones that would load,
 * return MAS_ERR_CLOSED. Jobs already running may still be ended. */
void mas_shutdown(mas_registry* registry);

/* Shuts down and frees. No other thread may be inside a call. No events are sent for the assets
 * left: the host drops their values. NULL is ignored. */
void mas_destroy(mas_registry* registry);

/* Registers a type of asset. Returns its number (>= 0). `name` must be new. */
int32_t mas_type_add(mas_registry* registry, const char* name, int32_t flags);

/* ---- Holding assets ------------------------------------------------------------------------- */

/* The asset `id` of `type`, one reference more: its number (> 0, never used again after it is
 * disposed), or a negative error. An asset that failed to load is returned as it is; mas_reload
 * tries it again. */
int64_t mas_acquire(mas_registry* registry, int32_t type, const char* id);

/* Gives one reference back. */
int32_t mas_release(mas_registry* registry, int64_t asset);

/* The number of an asset that exists, without a reference; 0 when there is none. */
int64_t mas_find(mas_registry* registry, int32_t type, const char* id);

/* The id the asset was asked for by: a host that shares the registry with another one learns so what a job or an event of its
 * own type is about when the other host asked for the asset. Copied into `out` as mas_error does; returns the full length in
 * bytes, or an error. */
int32_t mas_id(mas_registry* registry, int64_t asset, char* out, int32_t capacity);

/* MAS_STATE_*, or an error. */
int32_t mas_state(mas_registry* registry, int64_t asset);

/* References held, by the host and by dependents, or an error. */
int32_t mas_refs(mas_registry* registry, int64_t asset);

/* Waits until the asset is ready or failed, or can only go on on the owner thread (LOADED), or
 * `timeout_ms` passed (< 0 = no limit). Returns the state. It does not wait for a QUEUED asset to
 * be taken when nobody runs jobs: claim it first. */
int32_t mas_wait(mas_registry* registry, int64_t asset, int32_t timeout_ms);

/* Why the asset's last load failed, "" if it did not. Copied into `out` (UTF-8, terminated, cut to
 * `capacity`); returns the full length in bytes, or an error. */
int32_t mas_error(mas_registry* registry, int64_t asset, char* out, int32_t capacity);

/* ---- Loading -------------------------------------------------------------------------------- */

/* Takes the next load, waiting up to `timeout_ms` for one (< 0 = no limit). 1 = `out` is filled and
 * the job is this thread's, 0 = none came, or an error. */
int32_t mas_job_next(mas_registry* registry, int32_t timeout_ms, mas_job* out);

/* Takes the load of this asset if it is still QUEUED: 1 = the job is this thread's, 0 = not queued. */
int32_t mas_claim(mas_registry* registry, int64_t asset, mas_job* out);

/* `job` (the asset being loaded) reads this file, whether it exists or not. `path` as the watcher
 * reports it: the watched folder's prefix and '/' separators. */
int32_t mas_job_file(mas_registry* registry, int64_t job, const char* path);

/* `job` lists the files of `folder` (not of folders in it) whose names end with `suffix`: it goes
 * stale when one appears or disappears. */
int32_t mas_job_list(mas_registry* registry, int64_t job, const char* folder, const char* suffix);

/* `job` depends on another asset, which it holds from now on (until it is reloaded without it, or
 * disposed). Queues its load if it is new. Does not wait. Returns its number, or an error. */
int64_t mas_job_depend(mas_registry* registry, int64_t job, int32_t type, const char* id);

/* Waits until dependency `asset` of `job` has something to use; returns MAS_USE_*, MAS_RUN_JOB
 * (`out` is filled) or MAS_NO_VALUE, or an error. */
int32_t mas_job_resolve(mas_registry* registry, int64_t job, int64_t asset, mas_job* out);

/* Ends the job. `error` NULL = the host has the value; else why it failed. Everything the job named
 * is remembered either way, so a failed asset loads again when one of its files is mended. */
int32_t mas_job_end(mas_registry* registry, int64_t job, const char* error);

/* ---- The owner thread ----------------------------------------------------------------------- */

/* The next thing to do. Returns its kind (MAS_EVENT_NONE = nothing now), also in `out`, or an
 * error. Reload rounds start and land in here. */
int32_t mas_next_event(mas_registry* registry, mas_event* out);

/* Answers a MAS_EVENT_FINISH. `error` NULL = the value is complete; else why it is not: the asset,
 * and in a reload whatever was loaded against its new value, fails. */
int32_t mas_finish_end(mas_registry* registry, int64_t asset, const char* error);

/* ---- Changes -------------------------------------------------------------------------------- */

/* Watches every file under `folder` (UTF-8 path, folders in it included; names starting with '.'
 * are skipped) by looking at sizes and times every `interval_ms` (>= 10). A file is reported as
 * `prefix` + its path in the folder once it has stayed the same for one interval, so not while it
 * is being written. Several folders may be watched; the last interval given counts for all. */
int32_t mas_watch(mas_registry* registry, const char* folder, const char* prefix, int32_t interval_ms);

/* A file changed (MAS_FILE_*): the watcher's report, for hosts that learn of changes in another
 * way. Returns how many assets went stale, or an error. */
int32_t mas_changed(mas_registry* registry, const char* path, int32_t what);

/* Makes the asset stale without a change. */
int32_t mas_reload(mas_registry* registry, int64_t asset);

int32_t mas_get_stats(mas_registry* registry, mas_stats* out);

#ifdef __cplusplus
}
#endif
