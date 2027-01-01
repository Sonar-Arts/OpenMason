package com.openmason.engine.loop;

import com.openmason.engine.abi.FixedStepAbi;
import com.openmason.engine.abi.FixedStepAbi.mfs_step;
import com.openmason.engine.cenda.NativeApi;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;

/**
 * A simulation at its own rate: time goes in through {@link #advance}, whole ticks come out through {@link #consumeTick}. The binding of
 * {@code mfs_step} ({@code mason/fixed_step.h}). One thread at a time.
 */
public final class FixedStep {

    private static final long STEP_BYTES = mfs_step.BYTES;

    private static final NativeApi API = FixedStepAbi.API;

    private final MemorySegment step;

    /**
     * @param periodNs        a tick, in nanoseconds
     * @param maxCatchUpTicks how many ticks may wait; after a stall the rest is dropped
     */
    public FixedStep(long periodNs, int maxCatchUpTicks) {
        API.require();
        step = Arena.ofAuto().allocate(STEP_BYTES, 8);
        if (FixedStepAbi.mfs_init(step, periodNs, maxCatchUpTicks) != 0) {
            throw new IllegalArgumentException("a step of " + periodNs + " ns, " + maxCatchUpTicks + " ticks");
        }
    }

    /** Adds the time since the last call and returns how many ticks were dropped. */
    public long advance(long nowNs) {
        return FixedStepAbi.mfs_advance(step, nowNs);
    }

    /** Takes a tick; false when none waits. */
    public boolean consumeTick() {
        return FixedStepAbi.mfs_take(step) != 0;
    }

    public boolean hasPendingTick() {
        return FixedStepAbi.mfs_ready(step) != 0;
    }

    /** Nothing waits and the clock starts at {@code nowNs}: after a pause. */
    public void reset(long nowNs) {
        FixedStepAbi.mfs_restart(step, nowNs);
    }
}
