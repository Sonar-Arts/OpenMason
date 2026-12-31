package com.openmason.engine.rendering.frame;

import com.openmason.engine.abi.ProfileAbi;
import com.openmason.engine.rendering.CendaRender;
import java.util.function.ToIntBiFunction;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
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

    private static final String FAILURE = ProfileAbi.API.failure();

    private final Map<String, Integer> scopes = new HashMap<>();
    private final Map<String, Integer> counters = new HashMap<>();
    private MemorySegment ptr;
    private boolean recording;

    /** @throws IllegalStateException when the native library is unavailable */
    public FrameProfiler() {
        if (FAILURE != null) throw new IllegalStateException(FAILURE);
        ptr = ProfileAbi.mfp_create();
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
        check(ProfileAbi.mfp_start(live(), kind.code));
        recording = true;
    }

    /** Ends the window and waits for its queued frames. Returns how many whole frames it holds. */
    public int stop() {
        recording = false;
        return check(ProfileAbi.mfp_stop(live()));
    }

    /** A new frame starts here; scopes still open end with the old one. */
    public void frame() {
        if (!recording) return;
        check(ProfileAbi.mfp_frame(live()));
    }

    /** Opens the scope {@code name} inside the one that is open. */
    public void begin(String name) {
        if (!recording) return;
        int id = id(scopes, name, ProfileAbi::mfp_scope);
        check(ProfileAbi.mfp_begin(live(), id));
    }

    /** Closes the innermost scope, which must be {@code name}. */
    public void end(String name) {
        if (!recording) return;
        int id = id(scopes, name, ProfileAbi::mfp_scope);
        check(ProfileAbi.mfp_end(live(), id));
    }

    /** Adds {@code value} to this frame's counter {@code name}. */
    public void count(String name, double value) {
        if (!recording) return;
        int id = id(counters, name, ProfileAbi::mfp_counter);
        check(ProfileAbi.mfp_count(live(), id, value));
    }

    /** The last finished window as JSON; {@code {}} when there is none. */
    public String report() {
        MemorySegment text = ProfileAbi.mfp_report(live());
        return text.reinterpret(Long.MAX_VALUE).getString(0);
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
            ProfileAbi.mfp_destroy(ptr);
        } finally {
            ptr = null;
        }
    }

    private int id(Map<String, Integer> ids, String name, ToIntBiFunction<MemorySegment, MemorySegment> declare) {
        Integer known = ids.get(name);
        if (known != null) return known;
        try (Arena scratch = Arena.ofConfined()) {
            MemorySegment cName = scratch.allocateFrom(name);
            int id = check(declare.applyAsInt(live(), cName));
            ids.put(name, id);
            return id;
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
            MemorySegment text = ProfileAbi.mfp_last_error();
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
