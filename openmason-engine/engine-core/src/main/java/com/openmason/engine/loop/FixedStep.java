package com.openmason.engine.loop;

import com.openmason.engine.cenda.NativeApi;

import java.lang.foreign.Arena;
import java.lang.foreign.FunctionDescriptor;
import java.lang.foreign.MemorySegment;
import java.lang.invoke.MethodHandle;

import static java.lang.foreign.ValueLayout.ADDRESS;
import static java.lang.foreign.ValueLayout.JAVA_INT;
import static java.lang.foreign.ValueLayout.JAVA_LONG;

/**
 * A simulation at its own rate: time goes in through {@link #advance}, whole ticks come out through {@link #consumeTick}. The binding of
 * {@code mfs_step} ({@code mason/fixed_step.h}). One thread at a time.
 */
public final class FixedStep {

    /** Must equal {@code MFS_ABI_VERSION} in fixed_step.h (build-kernels.sh greps this spelling). */
    static final int EXPECTED_ABI = 1;

    private static final long STEP_BYTES = 40;

    private static final NativeApi API = NativeApi.open("Mason fixed step", "mfs_abi_version", EXPECTED_ABI);
    private static final MethodHandle INIT = API.function("mfs_init", FunctionDescriptor.of(JAVA_INT, ADDRESS, JAVA_LONG, JAVA_INT));
    private static final MethodHandle ADVANCE = API.function("mfs_advance", FunctionDescriptor.of(JAVA_LONG, ADDRESS, JAVA_LONG));
    private static final MethodHandle TAKE = API.function("mfs_take", FunctionDescriptor.of(JAVA_INT, ADDRESS));
    private static final MethodHandle READY = API.function("mfs_ready", FunctionDescriptor.of(JAVA_INT, ADDRESS));
    private static final MethodHandle RESTART = API.function("mfs_restart", FunctionDescriptor.ofVoid(ADDRESS, JAVA_LONG));

    private final MemorySegment step;

    /**
     * @param periodNs        a tick, in nanoseconds
     * @param maxCatchUpTicks how many ticks may wait; after a stall the rest is dropped
     */
    public FixedStep(long periodNs, int maxCatchUpTicks) {
        API.require();
        step = Arena.ofAuto().allocate(STEP_BYTES, 8);
        try {
            if ((int) INIT.invokeExact(step, periodNs, maxCatchUpTicks) != 0) {
                throw new IllegalArgumentException("a step of " + periodNs + " ns, " + maxCatchUpTicks + " ticks");
            }
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** Adds the time since the last call and returns how many ticks were dropped. */
    public long advance(long nowNs) {
        try {
            return (long) ADVANCE.invokeExact(step, nowNs);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** Takes a tick; false when none waits. */
    public boolean consumeTick() {
        try {
            return (int) TAKE.invokeExact(step) != 0;
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    public boolean hasPendingTick() {
        try {
            return (int) READY.invokeExact(step) != 0;
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** Nothing waits and the clock starts at {@code nowNs}: after a pause. */
    public void reset(long nowNs) {
        try {
            RESTART.invokeExact(step, nowNs);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }
}
