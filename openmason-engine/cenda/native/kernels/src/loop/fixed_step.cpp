// Mason fixed step (mfs_*): see mason/fixed_step.h.

#include "mason/fixed_step.h"

#include <algorithm>

static_assert(sizeof(mfs_step) == 40);  // the Java binding holds one

extern "C" {

int32_t mfs_abi_version(void) { return MFS_ABI_VERSION; }

int32_t mfs_init(mfs_step* s, int64_t period, int32_t most_ticks) {
    if (!s || period <= 0 || most_ticks < 1) return -1;
    *s = {period, period * most_ticks, 0, 0, 0, 0};
    return 0;
}

int64_t mfs_advance(mfs_step* s, int64_t now) {
    if (!s->started) {
        s->started = 1;
        s->last = now;
    }
    s->waiting += now - s->last;
    s->last = now;
    if (s->waiting <= s->most) return 0;
    const int64_t dropped = (s->waiting - s->most) / s->period;
    s->waiting = s->most;
    return dropped;
}

int32_t mfs_take(mfs_step* s) {
    if (s->waiting < s->period) return 0;
    s->waiting -= s->period;
    return 1;
}

int32_t mfs_ready(const mfs_step* s) { return s->waiting >= s->period; }

double mfs_fraction(const mfs_step* s) { return std::min(1.0, static_cast<double>(s->waiting) / static_cast<double>(s->period)); }

void mfs_restart(mfs_step* s, int64_t now) {
    s->waiting = 0;
    s->last = now;
    s->started = 1;
}

}  // extern "C"
