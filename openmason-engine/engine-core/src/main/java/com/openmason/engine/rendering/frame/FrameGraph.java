package com.openmason.engine.rendering.frame;

import com.openmason.engine.cenda.CendaKernels;
import com.openmason.engine.rendering.CendaRender;
import com.openmason.engine.rendering.gl.GlStateGuard;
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
import java.util.ArrayList;
import java.util.Arrays;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;
import java.util.Map;
import java.util.Objects;
import java.util.Set;
import java.util.function.BooleanSupplier;

/**
 * A frame's passes in draw order: the FFM binding of the engine's native frame graph ({@code mason/frame.h},
 * {@code mfg_*}, OpenMason #132). A host declares each pass once, by name, with the scene copies it reads and the
 * parts of the scene it writes, and hands over the code that draws it; {@link #render} then runs every active pass
 * in order. The native graph owns the order, the ONE shared copy of the scene's depth and colour (taken when a pass
 * asks and an earlier one has written that part since the last copy) and the GL state every pass starts from (the
 * baseline documented in the header).
 *
 * <p>{@link #insertBefore} and {@link #insertAfter} hook a pass into a frame someone else declared, at a pass's name.
 *
 * <p>{@code -Dopenmason.gl.stateguard=true} reads the GL state back after every pass and logs, once per finding, what
 * the pass left changed, and what the engine's native passes did beyond their contracts ({@link GlStateGuard}). It
 * stalls the driver: for debugging.
 *
 * <p>No Java fallback: without the native library the constructor throws {@link IllegalStateException}. A refused
 * declaration is an {@link IllegalArgumentException}; a call out of order an {@link IllegalStateException}. A graph
 * belongs to the thread that created it (the render thread). Declaring passes needs no GL context.
 */
public final class FrameGraph implements AutoCloseable {

    private static final Logger LOGGER = LoggerFactory.getLogger(FrameGraph.class);

    /** Must equal {@code MFG_ABI_VERSION} in frame.h (build-kernels.sh greps this spelling). */
    static final int EXPECTED_ABI = 1;

    static final int ERR_ARG = -1;

    /** {@code MFG_SCENE_DEPTH}: the scene's depth. */
    public static final int DEPTH = 1;
    /** {@code MFG_SCENE_COLOR}: the scene's colour. */
    public static final int COLOR = 2;
    /** Neither: a pass that reads nothing back, or draws only offscreen. */
    public static final int NONE = 0;

    private static final int BEFORE = 0, AFTER = 1;

    private static final boolean GUARD = GlStateGuard.ENABLED;

    private static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT;
    private static final ValueLayout.OfLong I64 = ValueLayout.JAVA_LONG;
    private static final AddressLayout ADDR = ValueLayout.ADDRESS;

    private static final String FAILURE;
    private static final MethodHandle LAST_ERROR;
    private static final MethodHandle CREATE;
    private static final MethodHandle ADD;
    private static final MethodHandle INSERT;
    private static final MethodHandle REMOVE;
    private static final MethodHandle ORDER;
    private static final MethodHandle FRAME_BEGIN;
    private static final MethodHandle PASS_BEGIN;
    private static final MethodHandle SCENE;
    private static final MethodHandle PASS_END;
    private static final MethodHandle FRAME_END;
    private static final MethodHandle COPIES;
    private static final MethodHandle GPU_BYTES;
    private static final MethodHandle SET_GUARD;
    private static final MethodHandle LEAKS;
    private static final MethodHandle DESTROY;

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
                    lookup.find("mfg_abi_version").orElseThrow(
                        () -> new IllegalStateException("library has no frame graph (mfg_abi_version missing)")),
                    FunctionDescriptor.of(I32)).invokeExact();
                if (have != EXPECTED_ABI) {
                    failure = "Mason frame graph at " + lib + " has ABI " + have + " (expected " + EXPECTED_ABI
                        + "); rebuild with openmason-engine/cenda/build-kernels.sh";
                    lookup = null;
                }
            }
        } catch (Throwable t) {
            failure = "Mason frame graph failed to load: " + t;
            lookup = null;
        }
        FAILURE = failure;
        LAST_ERROR = handle(lookup, "mfg_last_error", FunctionDescriptor.of(ADDR));
        CREATE = handle(lookup, "mfg_create", FunctionDescriptor.of(ADDR));
        ADD = handle(lookup, "mfg_add", FunctionDescriptor.of(I32, ADDR, ADDR, I32, I32));
        INSERT = handle(lookup, "mfg_insert", FunctionDescriptor.of(I32, ADDR, I32, ADDR, ADDR, I32, I32));
        REMOVE = handle(lookup, "mfg_remove", FunctionDescriptor.of(I32, ADDR, ADDR));
        ORDER = handle(lookup, "mfg_order", FunctionDescriptor.of(I32, ADDR, ADDR, I32));
        FRAME_BEGIN = handle(lookup, "mfg_frame_begin", FunctionDescriptor.of(I32, ADDR, ADDR));
        PASS_BEGIN = handle(lookup, "mfg_pass_begin", FunctionDescriptor.of(I32, ADDR, I32));
        SCENE = handle(lookup, "mfg_scene", FunctionDescriptor.of(I32, ADDR, I32, ADDR));
        PASS_END = handle(lookup, "mfg_pass_end", FunctionDescriptor.of(I32, ADDR, I32));
        FRAME_END = handle(lookup, "mfg_frame_end", FunctionDescriptor.of(I32, ADDR));
        COPIES = handle(lookup, "mfg_copies", FunctionDescriptor.of(I32, ADDR, ADDR));
        GPU_BYTES = handle(lookup, "mfg_gpu_bytes", FunctionDescriptor.of(I64, ADDR));
        SET_GUARD = handle(lookup, "mfg_guard", FunctionDescriptor.of(I32, ADDR, I32));
        LEAKS = handle(lookup, "mfg_leaks", FunctionDescriptor.of(ADDR, ADDR));
        DESTROY = handle(lookup, "mfg_destroy", FunctionDescriptor.ofVoid(ADDR));
        if (FAILURE != null) LOGGER.error(FAILURE);
    }

    private static MethodHandle handle(SymbolLookup lookup, String name, FunctionDescriptor fd) {
        if (lookup == null) return null;
        return lookup.find(name).map(symbol -> Linker.nativeLinker().downcallHandle(symbol, fd))
            .orElseThrow(() -> new IllegalStateException("frame graph symbol missing: " + name));
    }

    /** Draws one pass. */
    @FunctionalInterface
    public interface Body {
        /** Draws; GL is in the baseline state, with the frame's target bound. */
        void draw(Pass pass);
    }

    /** Told about every pass that runs, around its body and its state changes (profilers, benches). */
    public interface Listener {
        void before(String pass);

        void after(String pass);
    }

    /** The pass being drawn: what its body may ask of the frame. */
    public final class Pass {
        private int writes;
        private int wrote;

        private Pass() {
        }

        /**
         * The GL texture holding the scene's depth as it is now (nearest-filtered, the viewport's size). Ask before
         * the pass draws into the scene. The pass must have declared {@link #DEPTH} as read.
         */
        public int sceneDepth() {
            scene(DEPTH);
            return sceneOut.getAtIndex(I32, 0);
        }

        /** The GL texture holding the scene's colour as it is now (linear-filtered RGBA16F); see {@link #sceneDepth}. */
        public int sceneColor() {
            scene(COLOR);
            return sceneOut.getAtIndex(I32, 1);
        }

        /**
         * Says what the pass really wrote, a subset of what it declared: one that found nothing to draw says
         * {@link #NONE}, and the scene copies stay valid for the passes after it. Unsaid = everything it declared.
         */
        public void wrote(int parts) {
            if ((parts & ~writes) != 0) {
                throw new IllegalArgumentException("wrote a part of the scene the pass did not declare: " + parts);
            }
            wrote = parts;
        }
    }

    private record Entry(int id, String name, int writes, BooleanSupplier active, Body body) {
    }

    private final Arena arena = Arena.ofConfined();
    private final MemorySegment target = arena.allocate(20, 4); // mfg_target: framebuffer, viewport[4]
    private final MemorySegment sceneOut = arena.allocate(I32, 2);
    private final Map<Integer, Entry> entries = new HashMap<>();
    private final Set<String> reported = new HashSet<>();
    private final Pass pass = new Pass();
    private Entry[] order = new Entry[0];
    private Listener listener;
    private MemorySegment ptr;

    /** An empty graph. @throws IllegalStateException when the native library is unavailable */
    public FrameGraph() {
        if (FAILURE != null) throw new IllegalStateException(FAILURE);
        try {
            ptr = (MemorySegment) CREATE.invokeExact();
            if (ptr.equals(MemorySegment.NULL)) throw new IllegalStateException("mfg_create: " + lastError());
            if (GUARD) check((int) SET_GUARD.invokeExact(ptr, 1));
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /** True when the native graph loaded and passed its handshake. */
    public static boolean isAvailable() {
        return FAILURE == null;
    }

    /** Why the graph is unavailable, or null when it is available. */
    public static String unavailableReason() {
        return FAILURE;
    }

    /**
     * Appends a pass.
     *
     * @param name   unique in the graph, 1..63 bytes
     * @param reads  the scene copies it may ask for: {@link #DEPTH} | {@link #COLOR}, or {@link #NONE}
     * @param writes the parts of the scene it may draw to
     * @param active asked every frame, when the pass's turn comes; false skips it
     */
    public void add(String name, int reads, int writes, BooleanSupplier active, Body body) {
        declare(name, writes, active, body, cName -> (int) ADD.invokeExact(live(), cName, reads, writes));
    }

    /** {@link #add} for a pass that always runs. */
    public void add(String name, int reads, int writes, Body body) {
        add(name, reads, writes, () -> true, body);
    }

    /** Declares a pass right before the one named {@code anchor}. */
    public void insertBefore(String anchor, String name, int reads, int writes, BooleanSupplier active, Body body) {
        insert(BEFORE, anchor, name, reads, writes, active, body);
    }

    /** Declares a pass right after the one named {@code anchor} (before any inserted there earlier). */
    public void insertAfter(String anchor, String name, int reads, int writes, BooleanSupplier active, Body body) {
        insert(AFTER, anchor, name, reads, writes, active, body);
    }

    private void insert(int where, String anchor, String name, int reads, int writes, BooleanSupplier active, Body body) {
        Objects.requireNonNull(anchor, "anchor");
        declare(name, writes, active, body, cName -> {
            try (Arena scratch = Arena.ofConfined()) {
                MemorySegment cAnchor = scratch.allocateFrom(anchor);
                return (int) INSERT.invokeExact(live(), where, cAnchor, cName, reads, writes);
            }
        });
    }

    private interface Declaration {
        int run(MemorySegment name) throws Throwable;
    }

    private void declare(String name, int writes, BooleanSupplier active, Body body, Declaration declaration) {
        Objects.requireNonNull(name, "name");
        Objects.requireNonNull(active, "active");
        Objects.requireNonNull(body, "body");
        try (Arena scratch = Arena.ofConfined()) {
            int id = declaration.run(scratch.allocateFrom(name));
            check(Math.min(id, 0));
            entries.put(id, new Entry(id, name, writes, active, body));
        } catch (Throwable t) {
            throw rethrow(t);
        }
        reorder();
    }

    /** Removes a pass by name. */
    public void remove(String name) {
        try (Arena scratch = Arena.ofConfined()) {
            MemorySegment cName = scratch.allocateFrom(name);
            check((int) REMOVE.invokeExact(live(), cName));
        } catch (Throwable t) {
            throw rethrow(t);
        }
        entries.values().removeIf(entry -> entry.name.equals(name));
        reorder();
    }

    /** Reads the frame order back from the native graph. */
    private void reorder() {
        try (Arena scratch = Arena.ofConfined()) {
            int capacity = entries.size();
            MemorySegment ids = scratch.allocate(I32, Math.max(1, capacity));
            int count = (int) ORDER.invokeExact(live(), ids, capacity);
            check(Math.min(count, 0));
            Entry[] next = new Entry[count];
            for (int i = 0; i < count; i++) next[i] = entries.get(ids.getAtIndex(I32, i));
            order = next;
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /** The declared passes' names in frame order. */
    public List<String> order() {
        List<String> names = new ArrayList<>(order.length);
        for (Entry entry : order) names.add(entry.name);
        return names;
    }

    /** Who hears about every pass that runs; null for nobody. */
    public void setListener(Listener listener) {
        this.listener = listener;
    }

    /**
     * Runs the frame: every active pass, in order, into {@code framebuffer} (0 = the default one) and the viewport
     * given. Leaves GL in the baseline state. A body's exception ends the frame and is passed on.
     */
    public void render(int framebuffer, int x, int y, int width, int height) {
        CendaRender.requireGl();
        MemorySegment graph = live();
        target.setAtIndex(I32, 0, framebuffer);
        target.setAtIndex(I32, 1, x);
        target.setAtIndex(I32, 2, y);
        target.setAtIndex(I32, 3, width);
        target.setAtIndex(I32, 4, height);
        Throwable failure = null;
        try {
            check((int) FRAME_BEGIN.invokeExact(graph, target));
        } catch (Throwable t) {
            throw rethrow(t);
        }
        try {
            for (Entry entry : order) {
                if (entry.active.getAsBoolean()) run(graph, entry);
            }
        } catch (Throwable t) {
            failure = t;
        }
        try {
            check((int) FRAME_END.invokeExact(graph));
        } catch (Throwable t) {
            if (failure == null) failure = t;
            else failure.addSuppressed(t);
        }
        if (failure != null) throw rethrow(failure);
    }

    private void run(MemorySegment graph, Entry entry) throws Throwable {
        if (listener != null) listener.before(entry.name);
        check((int) PASS_BEGIN.invokeExact(graph, entry.id));
        pass.writes = entry.writes;
        pass.wrote = entry.writes;
        try {
            entry.body.draw(pass);
        } catch (Throwable t) {
            pass.wrote = entry.writes; // how far it got is unknown
            throw t;
        } finally {
            check((int) PASS_END.invokeExact(graph, pass.wrote));
        }
        if (GUARD) reportLeaks(graph, entry.name);
        if (listener != null) listener.after(entry.name);
    }

    private void reportLeaks(MemorySegment graph, String name) throws Throwable {
        MemorySegment text = (MemorySegment) LEAKS.invokeExact(graph);
        String leaks = text.reinterpret(4096).getString(0);
        if (!leaks.isEmpty() && reported.add(name + ": " + leaks)) {
            LOGGER.warn("[stateguard] pass '{}' left: {}", name, leaks);
        }
        for (String left : GlStateGuard.report().split("\n")) {
            if (!left.isEmpty() && reported.add(left)) LOGGER.warn("[stateguard] native pass left: {}", left);
        }
    }

    private void scene(int wants) {
        try {
            check((int) SCENE.invokeExact(live(), wants, sceneOut));
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /** Depth copies taken in the last frame (or so far in this one). */
    public int depthCopies() {
        return copies()[0];
    }

    /** Colour copies taken in the last frame (or so far in this one). */
    public int colorCopies() {
        return copies()[1];
    }

    private int[] copies() {
        try (Arena scratch = Arena.ofConfined()) {
            MemorySegment out = scratch.allocate(I32, 2);
            check((int) COPIES.invokeExact(live(), out));
            return out.toArray(I32);
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /** Bytes of GPU memory the scene copies hold. */
    public long gpuBytes() {
        try {
            return (long) GPU_BYTES.invokeExact(live());
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /** Deletes the scene copies; the GL context must be current once a frame has run. Idempotent. */
    @Override
    public void close() {
        if (ptr == null) return;
        try {
            DESTROY.invokeExact(ptr);
        } catch (Throwable t) {
            throw rethrow(t);
        } finally {
            ptr = null;
            entries.clear();
            order = new Entry[0];
            arena.close();
        }
    }

    @Override
    public String toString() {
        return "FrameGraph" + Arrays.toString(order().toArray());
    }

    private MemorySegment live() {
        if (ptr == null) throw new IllegalStateException("frame graph closed");
        return ptr;
    }

    private static void check(int result) {
        if (result >= 0) return;
        if (result == ERR_ARG) throw new IllegalArgumentException(lastError());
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
