/* Mason fixed step (mfs_*): time goes in, whole ticks come out, and what is left says how far the next one is (OpenMason #221).
 * For a simulation that runs at its own rate, with or without a window. Time is in nanoseconds of any steady clock.
 * Consumed by Java via FFM (com.openmason.engine.loop.FixedStep). One thread. */
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MFS_ABI_VERSION 1

/* The host's memory, filled by mfs_init. */
typedef struct mfs_step {
    int64_t period;
    int64_t most;   /* that may wait: period x ticks */
    int64_t waiting;
    int64_t last;
    int32_t started;
    int32_t reserved;
} mfs_step;

int32_t mfs_abi_version(void);

/* period: a tick, > 0. most_ticks: how many may wait, >= 1; after a stall the rest is dropped instead of made up for. Returns 0, or -1. */
int32_t mfs_init(mfs_step* s, int64_t period, int32_t most_ticks);

/* Adds the time since the last call (the first only starts the clock). Returns how many ticks were dropped. */
int64_t mfs_advance(mfs_step* s, int64_t now);
int32_t mfs_take(mfs_step* s);          /* 1: run a tick */
int32_t mfs_ready(const mfs_step* s);   /* 1: another one waits */
double mfs_fraction(const mfs_step* s); /* how far the next one is, 0 to 1 */
void mfs_restart(mfs_step* s, int64_t now); /* nothing waits, and the clock starts now: after a pause */

#ifdef __cplusplus
}
#endif
