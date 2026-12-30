package com.openmason.engine.net;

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
import java.nio.file.Path;

/**
 * FFM symbols of Mason networking ({@code mnt_*}, contract in {@code mason/net.h}, OpenMason #221). There is no Java
 * fallback: without the library a {@link NetworkServer} or {@link NetworkClient} throws with the reason.
 */
final class MasonNet {

    private static final Logger LOGGER = LoggerFactory.getLogger(MasonNet.class);

    /** Must equal {@code MNT_ABI_VERSION} in net.h (build-kernels.sh greps this spelling). */
    static final int EXPECTED_ABI = 1;

    /** Event kinds. */
    static final int CONNECTED = 0, PACKET = 1, DISCONNECTED = 2, NOTE = 3;
    /** Flags of an event and of a connection's state. */
    static final int OPEN = 1, WRITABLE = 2, LOCAL = 4;
    /** Flags of a send. */
    static final int DROPPABLE = 1, LAST = 2;

    /** {@code mnt_options}, {@code mnt_event}, {@code mnt_batch}, {@code mnt_stats}. */
    static final int OPTIONS_BYTES = 80, EVENT_BYTES = 40, BATCH_BYTES = 32, STATS_BYTES = 40;

    static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT;
    static final ValueLayout.OfLong I64 = ValueLayout.JAVA_LONG;
    static final AddressLayout ADDR = ValueLayout.ADDRESS;

    private static final String FAILURE;
    private static final MethodHandle LAST_ERROR;
    static final MethodHandle CREATE, CLOSE, LISTEN_TCP, LISTEN_LOCAL, CONNECT_TCP, CONNECT_LOCAL, RECEIVE, RELEASE, WAITING,
        SEND, SEND_BLOB, BATCH_BEGIN, BATCH_FLUSH, BATCH_END, STATE, DISCONNECT, SET_KICK, GET_STATS;
    static final MethodHandle BLOB_BOUND, BLOB_WRITE, BLOB_MEASURE, BLOB_READ;
    /** Bit n = this library reads blobs of method n. */
    static final int BLOB_METHODS;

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
                    lookup.find("mnt_abi_version").orElseThrow(
                        () -> new IllegalStateException("library has no networking (mnt_abi_version missing)")),
                    FunctionDescriptor.of(I32)).invokeExact();
                if (have != EXPECTED_ABI) {
                    failure = "Mason networking at " + lib + " has ABI " + have + " (expected " + EXPECTED_ABI
                        + "); rebuild with openmason-engine/cenda/build-kernels.sh";
                    lookup = null;
                }
            }
        } catch (Throwable t) {
            failure = "Mason networking failed to load: " + t;
            lookup = null;
        }
        FAILURE = failure;
        if (failure != null) LOGGER.error(failure);
        LAST_ERROR = handle(lookup, "mnt_last_error", FunctionDescriptor.of(ADDR));
        CREATE = handle(lookup, "mnt_open", FunctionDescriptor.of(I64, ADDR));
        CLOSE = handle(lookup, "mnt_close", FunctionDescriptor.ofVoid(I64));
        LISTEN_TCP = handle(lookup, "mnt_listen_tcp", FunctionDescriptor.of(I32, I64, ADDR, I32));
        LISTEN_LOCAL = handle(lookup, "mnt_listen_local", FunctionDescriptor.of(I32, I64, ADDR));
        CONNECT_TCP = handle(lookup, "mnt_connect_tcp", FunctionDescriptor.of(I64, I64, ADDR, I32, I32));
        CONNECT_LOCAL = handle(lookup, "mnt_connect_local", FunctionDescriptor.of(I64, I64, ADDR, I32));
        RECEIVE = handle(lookup, "mnt_receive", FunctionDescriptor.of(I32, I64, I32, ADDR));
        RELEASE = handle(lookup, "mnt_release", FunctionDescriptor.ofVoid(I64));
        WAITING = handle(lookup, "mnt_waiting", FunctionDescriptor.of(I32, I64));
        SEND = handle(lookup, "mnt_send", FunctionDescriptor.of(I32, I64, ADDR, I32, I32, ADDR, I32, I32));
        SEND_BLOB = handle(lookup, "mnt_send_blob", FunctionDescriptor.of(I32, I64, ADDR, I32, I32, ADDR, I32, I32, I32, I32));
        BATCH_BEGIN = handle(lookup, "mnt_batch_begin", FunctionDescriptor.ofVoid(I64));
        BATCH_FLUSH = handle(lookup, "mnt_batch_flush", FunctionDescriptor.ofVoid(I64));
        BATCH_END = handle(lookup, "mnt_batch_end", FunctionDescriptor.ofVoid(I64));
        STATE = handle(lookup, "mnt_state", FunctionDescriptor.of(I32, I64, I64));
        DISCONNECT = handle(lookup, "mnt_disconnect", FunctionDescriptor.ofVoid(I64, I64, ADDR));
        SET_KICK = handle(lookup, "mnt_set_kick", FunctionDescriptor.of(I32, I64, I32, ADDR, I32));
        GET_STATS = handle(lookup, "mnt_get_stats", FunctionDescriptor.of(I32, I64, ADDR));
        BLOB_BOUND = handle(lookup, "mnt_blob_bound", FunctionDescriptor.of(I64, I64));
        BLOB_WRITE = handle(lookup, "mnt_blob_write", FunctionDescriptor.of(I64, ADDR, I64, ADDR, I64, I32));
        BLOB_MEASURE = handle(lookup, "mnt_blob_measure", FunctionDescriptor.of(I32, ADDR, I64, I64, ADDR, ADDR));
        BLOB_READ = handle(lookup, "mnt_blob_read", FunctionDescriptor.of(I32, ADDR, I64, ADDR, I64));
        int methods = 0;
        if (failure == null) {
            try {
                methods = (int) handle(lookup, "mnt_blob_methods", FunctionDescriptor.of(I32)).invokeExact();
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }
        BLOB_METHODS = methods;
    }

    private MasonNet() {
    }

    private static MethodHandle handle(SymbolLookup lookup, String name, FunctionDescriptor fd) {
        if (lookup == null) return null;
        return lookup.find(name).map(symbol -> Linker.nativeLinker().downcallHandle(symbol, fd))
            .orElseThrow(() -> new IllegalStateException("networking symbol missing: " + name));
    }

    static void require() {
        if (FAILURE != null) throw new NetException(FAILURE);
    }

    /** {@code result}, unless it is an error. */
    static long check(long result) {
        if (result >= 0) return result;
        String why;
        try {
            why = ((MemorySegment) LAST_ERROR.invokeExact()).reinterpret(4096).getString(0);
        } catch (Throwable t) {
            throw rethrow(t);
        }
        throw new NetException(why);
    }

    static RuntimeException rethrow(Throwable t) {
        if (t instanceof RuntimeException r) return r;
        if (t instanceof Error e) throw e;
        return new IllegalStateException(t);
    }
}
