package com.openmason.engine.replication;

import com.openmason.engine.abi.ReplicationAbi;
import java.util.function.Consumer;

import java.lang.foreign.AddressLayout;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;
import java.lang.ref.Cleaner;

/**
 * FFM symbols of Mason entity replication ({@code mrp_*}, contract in {@code mason/replication.h}, OpenMason #135).
 * There is no Java fallback: when the library is missing or fails its handshake, creating a {@link ReplicationSchema},
 * {@link Interpolator} or {@link Prediction} throws with {@link #unavailableReason()}.
 */
public final class MasonReplication {

    static final int ERR_DATA = ReplicationAbi.MRP_ERR_DATA;
    /** {@code MRP_MAX_RECORD}: a buffer of this size holds any record or event. */
    static final int MAX_RECORD = ReplicationAbi.MRP_MAX_RECORD;
    static final int MAX_TEXT = ReplicationAbi.MRP_MAX_TEXT, MAX_SPAWN = ReplicationAbi.MRP_MAX_SPAWN;

    static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT;
    static final ValueLayout.OfLong I64 = ValueLayout.JAVA_LONG;
    static final ValueLayout.OfFloat F32 = ValueLayout.JAVA_FLOAT;
    static final ValueLayout.OfDouble F64 = ValueLayout.JAVA_DOUBLE;
    static final AddressLayout ADDR = ValueLayout.ADDRESS;

    static final Cleaner CLEANER = Cleaner.create();

    private static final String FAILURE = ReplicationAbi.API.failure();

    private MasonReplication() {
    }

    /** True when the native library loaded and passed its handshake. */
    public static boolean isAvailable() {
        return FAILURE == null;
    }

    /** Why replication is unavailable, or null when it is available. */
    public static String unavailableReason() {
        return FAILURE;
    }

    static void require() {
        if (FAILURE != null) throw new IllegalStateException(FAILURE);
    }

    /** {@code result}, unless it is an error. */
    static int check(int result) {
        if (result >= 0) return result;
        throw new IllegalArgumentException("Mason replication: " + lastError() + " (" + result + ")");
    }

    /** A created object, unless it is null. */
    static MemorySegment created(MemorySegment object) {
        if (!object.equals(MemorySegment.NULL)) return object;
        throw new IllegalArgumentException("Mason replication: " + lastError());
    }

    static String lastError() {
        try {
            return (ReplicationAbi.mrp_last_error()).reinterpret(1024).getString(0);
        } catch (Throwable t) {
            return "unknown error";
        }
    }

    static RuntimeException rethrow(Throwable t) {
        if (t instanceof RuntimeException r) return r;
        if (t instanceof Error e) throw e;
        return new IllegalStateException(t);
    }

    /** Frees a native object once its owner is unreachable. */
    record Destroy(Consumer<MemorySegment> destroy, MemorySegment object) implements Runnable {
        @Override
        public void run() {
            destroy.accept(object);
        }
    }
}
