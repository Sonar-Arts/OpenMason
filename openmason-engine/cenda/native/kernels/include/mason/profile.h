/* Mason frame profiler (mfp_*): where a frame's time goes, on the CPU and on the GPU, consumed by
 * Java via FFM (com.openmason.engine.rendering.frame.FrameProfiler).
 *
 * The host marks the start of every frame (mfp_frame) and brackets named SCOPES inside it; scopes
 * nest. While a window is being recorded the profiler keeps, for every frame and scope, the CPU time
 * between the brackets and the GPU time between two GL timestamps, and hands the whole window back as
 * JSON (mfp_report): mean and percentiles per scope, the frame times, the worst frames with what they
 * spent their time on.
 *
 * Two kinds of window, never mixed, because the second disturbs what the first measures:
 *     MFP_TIME   timestamps only: the numbers to quote
 *     MFP_WORK   pipeline statistics (GL 4.6): vertices, primitives and shader invocations per scope,
 *                each counted in the innermost scope that was open
 *
 * Contract notes:
 *  - Frame time is the GPU's cadence: the distance between two frames' start stamps on the GPU clock.
 *    With no window system throttling the host (a headless context) CPU time per iteration alone says
 *    little about what a player would see.
 *  - At most MFP_IN_FLIGHT frames are queued: mfp_frame waits for the oldest one's results, as a swap
 *    chain would, and before the driver's own limit makes some innocent GL call of the host wait. That wait is reported (wait_ms) and is not CPU work: a window whose frames mostly
 *    wait is GPU bound, one that never does is CPU bound. In a CPU bound window a GPU scope can span
 *    time the GPU idled for its next command, so GPU times are upper bounds there.
 *  - cpu is the wall clock between the brackets, busy the time the thread really ran (POSIX; elsewhere
 *    the wall clock): a scope that takes long and is not busy sleeps in the driver, usually because a
 *    call in it reads something back from the GPU.
 *  - Outside a window every call returns at once and issues no GL: scopes can stay in shipping code.
 *  - Lives in libcenda_kernels with its OWN handshake (mfp_abi_version). GL comes from cx_gl_load.
 *  - Threading: a profiler belongs to the render thread. mfp_last_error is per thread.
 *  - Errors: int32_t functions return MFP_OK (or a documented non-negative value) or MFP_ERR_*.
 */
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MFP_ABI_VERSION 1
#define MFP_IN_FLIGHT 2   /* frames queued while recording: one drawing, one ready behind it */
#define MFP_MAX_DEPTH 16  /* nested scopes */
#define MFP_MAX_NAME 63   /* bytes of a scope or counter name, without the terminator */

enum {
    MFP_OK = 0,
    MFP_ERR_ARG = -1,   /* null pointer, unknown id, bad name */
    MFP_ERR_STATE = -2, /* scopes closed out of order, a window started twice */
    MFP_ERR_GL = -3,    /* GL not loaded, or no pipeline statistics (GL 4.6) */
    MFP_ERR_ALLOC = -4  /* out of memory */
};

/* What a window records. */
enum {
    MFP_TIME = 1,
    MFP_WORK = 2
};

typedef struct mfp_profiler mfp_profiler;

int32_t mfp_abi_version(void);
const char* mfp_last_error(void);

mfp_profiler* mfp_create(void);

/* The id of the scope (or counter) called `name`, declared on first use. Names are 1 .. MFP_MAX_NAME
 * bytes of printable ASCII without '"' or '\'. A scope's parent is the scope open when it first ran. */
int32_t mfp_scope(mfp_profiler* p, const char* name);
int32_t mfp_counter(mfp_profiler* p, const char* name);

/* Starts a window of kind MFP_TIME or MFP_WORK with the next mfp_frame; earlier samples are gone. */
int32_t mfp_start(mfp_profiler* p, int32_t kind);

/* Ends the window: waits for the frames still queued. Returns the number of whole frames recorded.
 * 0 when none was being recorded. */
int32_t mfp_stop(mfp_profiler* p);

/* A new frame starts here (and the last one ends; scopes left open are closed). GL. */
int32_t mfp_frame(mfp_profiler* p);

/* Opens a scope inside the open one; closes the innermost one, which must be `scope`. GL. */
int32_t mfp_begin(mfp_profiler* p, int32_t scope);
int32_t mfp_end(mfp_profiler* p, int32_t scope);

/* Adds to a counter for this frame. No GL. */
int32_t mfp_count(mfp_profiler* p, int32_t counter, double value);

/* The last finished window as JSON (UTF-8, terminated); "{}" when there is none. Valid until the next
 * call on this profiler. Times are milliseconds; a frame in which a scope did not run counts as 0.
 *   {"kind":"time","frames":N,
 *    "frame_ms":{mean,p50,p95,p99,max}, "cpu_ms":{..}, "busy_ms":{..}, "wait_ms":{..}, "gpu_ms":{..},
 *    "scopes":[{"name","parent","calls","cpu":{..},"busy","gpu":{..}}],      kind "time"
 *    "scopes":[{"name","parent","vertices","primitives","vs","clipped","fs","cs"}],   kind "work"
 *    "counters":[{"name",mean,p50,p95,p99,max}],
 *    "worst":[{"frame","frame_ms","cpu_ms","gpu_ms","scopes":[{"name","cpu","gpu"}]}]}
 * gpu_ms is the sum of the outermost scopes; the "work" numbers are means per frame, own work only. */
const char* mfp_report(mfp_profiler* p);

/* Deletes the queries (needs the context current once a window was recorded). NULL is ignored. */
void mfp_destroy(mfp_profiler* p);

#ifdef __cplusplus
}
#endif
