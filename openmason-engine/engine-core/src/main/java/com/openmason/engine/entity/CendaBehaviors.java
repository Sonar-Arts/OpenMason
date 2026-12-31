package com.openmason.engine.entity;

import com.openmason.engine.abi.BehaviorAbi;
import com.openmason.engine.abi.BehaviorAbi.cb_behavior_desc;

import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;

/**
 * FFM symbols of the Cenda behaviour scheduler ({@code cb_*} in {@code libcenda_kernels}, contract in
 * {@code cenda/native/kernels/include/cenda/behavior.h}, OpenMason #115). Only the library handshake
 * and the method handles live here; {@link BehaviorScheduler} is the API.
 *
 * <p>No Java fallback: when the library is missing or fails the {@code cb_abi_version} handshake,
 * {@link #isAvailable()} is false, {@link #unavailableReason()} says why, and
 * {@link BehaviorScheduler#create} throws with that reason.
 */
public final class CendaBehaviors {

    static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT;
    static final ValueLayout.OfFloat F32 = ValueLayout.JAVA_FLOAT;
    static final java.lang.foreign.AddressLayout ADDR = ValueLayout.ADDRESS;

    /** {@code cb_behavior_desc}. */
    static final long DESC_BYTES = cb_behavior_desc.BYTES;

    static final int OP_SHOULD_CONTINUE = BehaviorAbi.CB_OP_SHOULD_CONTINUE;
    static final int OP_CAN_START = BehaviorAbi.CB_OP_CAN_START;
    static final int OP_START = BehaviorAbi.CB_OP_START;
    static final int OP_STOP = BehaviorAbi.CB_OP_STOP;
    static final int OP_TICK = BehaviorAbi.CB_OP_TICK;
    static final int OP_RANDOM = BehaviorAbi.CB_OP_RANDOM;

    static final int OK = BehaviorAbi.CB_OK;
    static final int ERR_HOST = BehaviorAbi.CB_ERR_HOST;

    /** {@code cb_host_fn}: (user, op, index, dt, out_random) -> int. */

    private static final String FAILURE = BehaviorAbi.API.failure();

    private CendaBehaviors() {
    }

    /** True when the native scheduler loaded and passed its handshake. */
    public static boolean isAvailable() {
        return FAILURE == null;
    }

    /** Why the native scheduler is unavailable, or null when it is available. */
    public static String unavailableReason() {
        return FAILURE;
    }

    static String lastError() {
        try {
            MemorySegment text = BehaviorAbi.cb_last_error();
            return text.reinterpret(1024).getString(0);
        } catch (Throwable t) {
            return "unknown error";
        }
    }

    static RuntimeException rethrow(Throwable t) {
        if (t instanceof RuntimeException r) return r;
        if (t instanceof Error e) throw e;
        return new IllegalStateException(t);
    }
}
