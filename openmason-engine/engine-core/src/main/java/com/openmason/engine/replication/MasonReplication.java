package com.openmason.engine.replication;

import com.openmason.engine.cenda.CendaKernels;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.lang.foreign.AddressLayout;
import java.lang.foreign.Arena;
import java.lang.foreign.FunctionDescriptor;
import java.lang.foreign.Linker;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.SymbolLookup;
import java.lang.foreign.ValueLayout;
import java.lang.invoke.MethodHandle;
import java.lang.ref.Cleaner;
import java.nio.file.Path;

/**
 * FFM symbols of Mason entity replication ({@code mrp_*}, contract in {@code mason/replication.h}, OpenMason #135).
 * There is no Java fallback: when the library is missing or fails its handshake, creating a {@link ReplicationSchema},
 * {@link Interpolator} or {@link Prediction} throws with {@link #unavailableReason()}.
 */
public final class MasonReplication {

    private static final Logger LOGGER = LoggerFactory.getLogger(MasonReplication.class);

    /** Must equal {@code MRP_ABI_VERSION} in replication.h (build-kernels.sh greps this spelling). */
    static final int EXPECTED_ABI = 1;

    static final int ERR_DATA = -2;
    /** {@code MRP_MAX_RECORD}: a buffer of this size holds any record or event. */
    static final int MAX_RECORD = 65536;
    static final int MAX_TEXT = 4096, MAX_SPAWN = 16384;

    static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT;
    static final ValueLayout.OfLong I64 = ValueLayout.JAVA_LONG;
    static final ValueLayout.OfFloat F32 = ValueLayout.JAVA_FLOAT;
    static final ValueLayout.OfDouble F64 = ValueLayout.JAVA_DOUBLE;
    static final AddressLayout ADDR = ValueLayout.ADDRESS;

    static final Cleaner CLEANER = Cleaner.create();

    private static final String FAILURE;
    private static final MethodHandle LAST_ERROR;
    static final MethodHandle SCHEMA_CREATE, SCHEMA_DESTROY, SCHEMA_TYPE;
    static final MethodHandle SERVER_CREATE, SERVER_DESTROY, SERVER_CLEAR, VIEWER, VIEWER_RESET, VIEWER_RESEND,
        VIEWER_REMOVE, TRACK, TICK, UNTRACK, RESEND_FIELDS, WANTED, SPAWN_DATA, EMIT, OUTGOING, TAKE, DROPPED;
    static final MethodHandle CLIENT_CREATE, CLIENT_DESTROY, CLIENT_CLEAR, INGEST, EVENTS, DEFER, UNKNOWN_MOVES;
    static final MethodHandle INTERP_SIZE, INTERP_INIT, INTERP_SEED, INTERP_RECEIVE, INTERP_SAMPLE, INTERP_LATEST;
    static final MethodHandle PREDICT_CREATE, PREDICT_DESTROY, PREDICT_RESET, PREDICT_PUSH, PREDICT_ACK, PREDICT_REPLAY,
        PREDICT_REPLAYED;

    static {
        String failure = null;
        SymbolLookup lookup = null;
        try {
            Path lib = CendaKernels.libraryPath().orElse(null);
            if (lib == null) {
                failure = "Open Mason native library not found (searched -Dcenda.kernels.path, CENDA_KERNELS_PATH, the "
                    + "build folders and the copy packaged in engine-core); build it with openmason-engine/cenda/build-kernels.sh";
            } else {
                lookup = SymbolLookup.libraryLookup(lib, Arena.global());
                int have = (int) Linker.nativeLinker().downcallHandle(
                    lookup.find("mrp_abi_version").orElseThrow(
                        () -> new IllegalStateException("library has no replication (mrp_abi_version missing)")),
                    FunctionDescriptor.of(I32)).invokeExact();
                if (have != EXPECTED_ABI) {
                    failure = "Mason replication at " + lib + " has ABI " + have + " (expected " + EXPECTED_ABI
                        + "); rebuild with openmason-engine/cenda/build-kernels.sh";
                    lookup = null;
                }
            }
        } catch (Throwable t) {
            failure = "Mason replication failed to load: " + t;
            lookup = null;
        }
        FAILURE = failure;
        if (failure != null) LOGGER.error(failure);
        Linker.Option heap = Linker.Option.critical(true); // short calls on Java arrays
        LAST_ERROR = handle(lookup, "mrp_last_error", FunctionDescriptor.of(ADDR));

        SCHEMA_CREATE = handle(lookup, "mrp_schema_create", FunctionDescriptor.of(ADDR));
        SCHEMA_DESTROY = handle(lookup, "mrp_schema_destroy", FunctionDescriptor.ofVoid(ADDR));
        SCHEMA_TYPE = handle(lookup, "mrp_schema_type", FunctionDescriptor.of(I32, ADDR, I32, ADDR, I32));

        SERVER_CREATE = handle(lookup, "mrp_server_create", FunctionDescriptor.of(ADDR, ADDR, ADDR));
        SERVER_DESTROY = handle(lookup, "mrp_server_destroy", FunctionDescriptor.ofVoid(ADDR));
        SERVER_CLEAR = handle(lookup, "mrp_server_clear", FunctionDescriptor.of(I32, ADDR));
        VIEWER = handle(lookup, "mrp_server_viewer", FunctionDescriptor.of(I32, ADDR, I32, F64, F64, I32));
        VIEWER_RESET = handle(lookup, "mrp_server_viewer_reset", FunctionDescriptor.of(I32, ADDR, I32));
        VIEWER_RESEND = handle(lookup, "mrp_server_viewer_resend", FunctionDescriptor.of(I32, ADDR, I32));
        VIEWER_REMOVE = handle(lookup, "mrp_server_viewer_remove", FunctionDescriptor.of(I32, ADDR, I32));
        TRACK = handle(lookup, "mrp_server_track", FunctionDescriptor.of(I32, ADDR, ADDR, I32));
        TICK = handle(lookup, "mrp_server_tick", FunctionDescriptor.of(I32, ADDR, ADDR, I32));
        UNTRACK = handle(lookup, "mrp_server_untrack", FunctionDescriptor.of(I32, ADDR, I32));
        RESEND_FIELDS = handle(lookup, "mrp_server_resend_fields", FunctionDescriptor.of(I32, ADDR, I32, I32, I32));
        WANTED = handle(lookup, "mrp_server_wanted", FunctionDescriptor.of(I32, ADDR, ADDR, I32));
        SPAWN_DATA = handle(lookup, "mrp_server_spawn_data", FunctionDescriptor.of(I32, ADDR, I32, ADDR, I32));
        EMIT = handle(lookup, "mrp_server_emit", FunctionDescriptor.of(I32, ADDR));
        OUTGOING = handle(lookup, "mrp_server_outgoing", FunctionDescriptor.of(I32, ADDR, ADDR, I32));
        TAKE = handle(lookup, "mrp_server_take", FunctionDescriptor.of(I32, ADDR, I32, I32, ADDR, I32));
        DROPPED = handle(lookup, "mrp_server_dropped", FunctionDescriptor.of(I32, ADDR, I32));

        CLIENT_CREATE = handle(lookup, "mrp_client_create", FunctionDescriptor.of(ADDR, ADDR));
        CLIENT_DESTROY = handle(lookup, "mrp_client_destroy", FunctionDescriptor.ofVoid(ADDR));
        CLIENT_CLEAR = handle(lookup, "mrp_client_clear", FunctionDescriptor.of(I32, ADDR));
        INGEST = handle(lookup, "mrp_client_ingest", FunctionDescriptor.of(I32, ADDR, ADDR, I32), heap);
        EVENTS = handle(lookup, "mrp_client_events", FunctionDescriptor.of(I32, ADDR, I32, ADDR, I32));
        DEFER = handle(lookup, "mrp_client_defer", FunctionDescriptor.of(I32, ADDR, I32));
        UNKNOWN_MOVES = handle(lookup, "mrp_client_unknown_moves", FunctionDescriptor.of(I64, ADDR));

        INTERP_SIZE = handle(lookup, "mrp_interp_size", FunctionDescriptor.of(I32));
        INTERP_INIT = handle(lookup, "mrp_interp_init", FunctionDescriptor.of(I32, ADDR, ADDR), heap);
        INTERP_SEED = handle(lookup, "mrp_interp_seed",
            FunctionDescriptor.of(I32, ADDR, F64, F64, F64, F32, F32, I64), heap);
        INTERP_RECEIVE = handle(lookup, "mrp_interp_receive",
            FunctionDescriptor.of(I32, ADDR, F64, F64, F64, F32, F32, F64, F64, F64, F32, I32, I64), heap);
        INTERP_SAMPLE = handle(lookup, "mrp_interp_sample", FunctionDescriptor.of(I32, ADDR, I64, ADDR), heap);
        INTERP_LATEST = handle(lookup, "mrp_interp_latest", FunctionDescriptor.of(I32, ADDR, ADDR), heap);

        PREDICT_CREATE = handle(lookup, "mrp_predict_create", FunctionDescriptor.of(ADDR, I32, I32, I32, F64));
        PREDICT_DESTROY = handle(lookup, "mrp_predict_destroy", FunctionDescriptor.ofVoid(ADDR));
        PREDICT_RESET = handle(lookup, "mrp_predict_reset", FunctionDescriptor.of(I32, ADDR));
        PREDICT_PUSH = handle(lookup, "mrp_predict_push", FunctionDescriptor.of(I32, ADDR, ADDR, ADDR), heap);
        PREDICT_ACK = handle(lookup, "mrp_predict_ack", FunctionDescriptor.of(I32, ADDR, I32, ADDR), heap);
        PREDICT_REPLAY = handle(lookup, "mrp_predict_replay", FunctionDescriptor.of(I32, ADDR, ADDR, ADDR), heap);
        PREDICT_REPLAYED = handle(lookup, "mrp_predict_replayed", FunctionDescriptor.of(I32, ADDR, ADDR), heap);
    }

    private MasonReplication() {
    }

    private static MethodHandle handle(SymbolLookup lookup, String name, FunctionDescriptor fd, Linker.Option... options) {
        if (lookup == null) return null;
        return lookup.find(name).map(symbol -> Linker.nativeLinker().downcallHandle(symbol, fd, options))
            .orElseThrow(() -> new IllegalStateException("replication symbol missing: " + name));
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
            return ((MemorySegment) LAST_ERROR.invokeExact()).reinterpret(1024).getString(0);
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
    record Destroy(MethodHandle destroy, MemorySegment object) implements Runnable {
        @Override
        public void run() {
            try {
                destroy.invokeExact(object);
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }
    }
}
