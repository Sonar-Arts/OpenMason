package com.openmason.engine.rendering.frame;

import com.openmason.engine.cenda.CendaKernels;
import com.openmason.engine.rendering.CendaRender;

import java.lang.foreign.AddressLayout;
import java.lang.foreign.Arena;
import java.lang.foreign.FunctionDescriptor;
import java.lang.foreign.Linker;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.SymbolLookup;
import java.lang.foreign.ValueLayout;
import java.lang.invoke.MethodHandle;
import java.nio.file.Path;
import java.util.HashMap;
import java.util.Map;

/**
 * Where a frame's time goes, on the CPU and the GPU: the FFM binding of the engine's native frame profiler
 * ({@code mason/profile.h}, {@code mfp_*}). The host calls {@link #frame} where a frame starts and brackets the parts
 * of it with {@link #begin} / {@link #end}; {@link #passListener} does that for every pass of a {@link FrameGraph}.
 * Between {@link #start} and {@link #stop} it records; {@link #report} returns the window as JSON (the header
 * describes it).
 *
 * <p>Outside a window every call returns at once without a native call, so scopes can stay in shipping code.
 * Render thread only. No Java fallback: the constructor throws {@link IllegalStateException} without the library.
 */
public final class FrameProfiler implements AutoCloseable {

    /** Must equal {@code MFP_ABI_VERSION} in profile.h (build-kernels.sh greps this spelling). */
    static final int EXPECTED_ABI = 1;

    /** What a window records; the second disturbs what the first measures. */
    public enum Kind {
        /** CPU and GPU times ({@code MFP_TIME}). */
        TIME(1),
        /** Vertices, primitives and shader invocations ({@code MFP_WORK}, GL 4.6). */
        WORK(2);

        private final int code;

        Kind(int code) {
            this.code = code;
        }
    }

    private static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT;
    private static final AddressLayout ADDR = ValueLayout.ADDRESS;

    private static final String FAILURE;
    private static final MethodHandle LAST_ERROR;
    private static final MethodHandle CREATE;
    private static final MethodHandle SCOPE;
    private static final MethodHandle COUNTER;
    private static final MethodHandle START;
    private static final MethodHandle STOP;
    private static final MethodHandle FRAME;
    private static final MethodHandle BEGIN;
    private static final MethodHandle END;
    private static final MethodHandle COUNT;
    private static final MethodHandle REPORT;
    private static final MethodHandle DESTROY;

    static {
        String failure = null;
        SymbolLookup lookup = null;
        try {
            Path lib = CendaKernels.libraryPath().orElse(null);
            if (lib == null) {
                failure = "Open Mason native library not found; build it with openmason-engine/cenda/build-kernels.sh";
            } else {
                lookup = SymbolLookup.libraryLookup(lib, Arena.global());
                int have = (int) Linker.nativeLinker().downcallHandle(
                    lookup.find("mfp_abi_version").orElseThrow(
                        () -> new IllegalStateException("library has no frame profiler (mfp_abi_version missing)")),
                    FunctionDescriptor.of(I32)).invokeExact();
                if (have != EXPECTED_ABI) {
                    failure = "Mason frame profiler at " + lib + " has ABI " + have + " (expected " + EXPECTED_ABI
                        + "); rebuild with openmason-engine/cenda/build-kernels.sh";
                    lookup = null;
                }
            }
        } catch (Throwable t) {
            failure = "Mason frame profiler failed to load: " + t;
            lookup = null;
        }
        FAILURE = failure;
        LAST_ERROR = handle(lookup, "mfp_last_error", FunctionDescriptor.of(ADDR));
        CREATE = handle(lookup, "mfp_create", FunctionDescriptor.of(ADDR));
        SCOPE = handle(lookup, "mfp_scope", FunctionDescriptor.of(I32, ADDR, ADDR));
        COUNTER = handle(lookup, "mfp_counter", FunctionDescriptor.of(I32, ADDR, ADDR));
        START = handle(lookup, "mfp_start", FunctionDescriptor.of(I32, ADDR, I32));
        STOP = handle(lookup, "mfp_stop", FunctionDescriptor.of(I32, ADDR));
        FRAME = handle(lookup, "mfp_frame", FunctionDescriptor.of(I32, ADDR));
        BEGIN = handle(lookup, "mfp_begin", FunctionDescriptor.of(I32, ADDR, I32));
        END = handle(lookup, "mfp_end", FunctionDescriptor.of(I32, ADDR, I32));
        COUNT = handle(lookup, "mfp_count", FunctionDescriptor.of(I32, ADDR, I32, ValueLayout.JAVA_DOUBLE));
        REPORT = handle(lookup, "mfp_report", FunctionDescriptor.of(ADDR, ADDR));
        DESTROY = handle(lookup, "mfp_destroy", FunctionDescriptor.ofVoid(ADDR));
    }

    private static MethodHandle handle(SymbolLookup lookup, String name, FunctionDescriptor fd) {
        if (lookup == null) return null;
        return lookup.find(name).map(symbol -> Linker.nativeLinker().downcallHandle(symbol, fd))
            .orElseThrow(() -> new IllegalStateException("frame profiler symbol missing: " + name));
    }

    private final Map<String, Integer> scopes = new HashMap<>();
    private final Map<String, Integer> counters = new HashMap<>();
    private MemorySegment ptr;
    private boolean recording;

    /** @throws IllegalStateException when the native library is unavailable */
    public FrameProfiler() {
        if (FAILURE != null) throw new IllegalStateException(FAILURE);
        try {
            ptr = (MemorySegment) CREATE.invokeExact();
        } catch (Throwable t) {
            throw rethrow(t);
        }
        if (ptr.equals(MemorySegment.NULL)) throw new IllegalStateException("mfp_create: " + lastError());
    }

    /** True when the native profiler loaded and passed its handshake. */
    public static boolean isAvailable() {
        return FAILURE == null;
    }

    /** Whether a window is being recorded. */
    public boolean recording() {
        return recording;
    }

    /** Starts a window with the next {@link #frame}. @throws IllegalStateException refused (GL too old, one is open) */
    public void start(Kind kind) {
        CendaRender.requireGl();
        try {
            check((int) START.invokeExact(live(), kind.code));
        } catch (Throwable t) {
            throw rethrow(t);
        }
        recording = true;
    }

    /** Ends the window and waits for its queued frames. Returns how many whole frames it holds. */
    public int stop() {
        recording = false;
        try {
            return check((int) STOP.invokeExact(live()));
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /** A new frame starts here; scopes still open end with the old one. */
    public void frame() {
        if (!recording) return;
        try {
            check((int) FRAME.invokeExact(live()));
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /** Opens the scope {@code name} inside the one that is open. */
    public void begin(String name) {
        if (!recording) return;
        int id = id(scopes, name, SCOPE);
        try {
            check((int) BEGIN.invokeExact(live(), id));
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /** Closes the innermost scope, which must be {@code name}. */
    public void end(String name) {
        if (!recording) return;
        int id = id(scopes, name, SCOPE);
        try {
            check((int) END.invokeExact(live(), id));
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /** Adds {@code value} to this frame's counter {@code name}. */
    public void count(String name, double value) {
        if (!recording) return;
        int id = id(counters, name, COUNTER);
        try {
            check((int) COUNT.invokeExact(live(), id, value));
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /** The last finished window as JSON; {@code {}} when there is none. */
    public String report() {
        try {
            MemorySegment text = (MemorySegment) REPORT.invokeExact(live());
            return text.reinterpret(Long.MAX_VALUE).getString(0);
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /** A listener that brackets every pass of a frame graph with a scope of the pass's name. */
    public FrameGraph.Listener passListener() {
        return new FrameGraph.Listener() {
            @Override
            public void before(String pass) {
                begin(pass);
            }

            @Override
            public void after(String pass) {
                end(pass);
            }
        };
    }

    /** Deletes the queries (context current). Idempotent. */
    @Override
    public void close() {
        if (ptr == null) return;
        recording = false;
        try {
            DESTROY.invokeExact(ptr);
        } catch (Throwable t) {
            throw rethrow(t);
        } finally {
            ptr = null;
        }
    }

    private int id(Map<String, Integer> ids, String name, MethodHandle declare) {
        Integer known = ids.get(name);
        if (known != null) return known;
        try (Arena scratch = Arena.ofConfined()) {
            MemorySegment cName = scratch.allocateFrom(name);
            int id = check((int) declare.invokeExact(live(), cName));
            ids.put(name, id);
            return id;
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    private MemorySegment live() {
        if (ptr == null) throw new IllegalStateException("frame profiler closed");
        return ptr;
    }

    private static int check(int result) {
        if (result >= 0) return result;
        if (result == -1) throw new IllegalArgumentException(lastError());
        throw new IllegalStateException(lastError());
    }

    private static String lastError() {
        try {
            MemorySegment text = (MemorySegment) LAST_ERROR.invokeExact();
            return text.reinterpret(4096).getString(0);
        } catch (Throwable t) {
            return "unknown error";
        }
    }

    private static RuntimeException rethrow(Throwable t) {
        if (t instanceof RuntimeException r) return r;
        if (t instanceof Error e) throw e;
        return new IllegalStateException(t);
    }
}
