// A simulation at its own rate over mason/fixed_step.h: time goes in, whole ticks come out.
//
//     mason::host::FixedStep step(50'000'000, 5);   // 20 ticks a second, at most 5 to catch up with
//     step.advance(now);                            // nanoseconds of any steady clock
//     while (step.take()) tick();
//     draw(step.fraction());
//
// THREADS. One at a time.
#pragma once

#include "mason/fixed_step.h"
#include "mason/host/error.hpp"

#include <cstdint>
#include <string>

namespace mason::host {

class FixedStep {
public:
    // period: a tick, in nanoseconds. most_ticks: how many may wait; after a stall the rest is dropped.
    FixedStep(int64_t period, int32_t most_ticks) {
        if (mfs_init(&step_, period, most_ticks) != 0) {
            throw Error("not a step: " + std::to_string(period) + " ns, " + std::to_string(most_ticks) + " ticks");
        }
    }

    // Adds the time since the last call, of which the first only starts the clock. Returns how many ticks were dropped.
    int64_t advance(int64_t now) { return mfs_advance(&step_, now); }

    // Takes a tick; false when none waits.
    bool take() { return mfs_take(&step_) != 0; }
    bool ready() const { return mfs_ready(&step_) != 0; }

    // How far the next tick is, 0 to 1.
    double fraction() const { return mfs_fraction(&step_); }

    // Nothing waits and the clock starts now: after a pause.
    void restart(int64_t now) { mfs_restart(&step_, now); }

private:
    mfs_step step_{};
};

}  // namespace mason::host
