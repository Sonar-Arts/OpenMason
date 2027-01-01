package com.openmason.engine.rendering.frame;

import com.openmason.engine.abi.FrameAbi;
import com.openmason.engine.rendering.CendaRender;
import com.openmason.engine.rendering.gl.GlStateGuard;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;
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

    static final int ERR_ARG = FrameAbi.MFG_ERR_ARG;

    /** {@code MFG_SCENE_DEPTH}: the scene's depth. */
    public static final int DEPTH = FrameAbi.MFG_SCENE_DEPTH;
    /** {@code MFG_SCENE_COLOR}: the scene's colour. */
    public static final int COLOR = FrameAbi.MFG_SCENE_COLOR;
    /** Neither: a pass that reads nothing back, or draws only offscreen. */
    public static final int NONE = 0;

    private static final int BEFORE = FrameAbi.MFG_BEFORE, AFTER = FrameAbi.MFG_AFTER;

    private static final boolean GUARD = GlStateGuard.ENABLED;

    private static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT;

    private static final String FAILURE = FrameAbi.API.failure();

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
        ptr = FrameAbi.mfg_create();
        if (ptr.equals(MemorySegment.NULL)) throw new IllegalStateException("mfg_create: " + lastError());
        if (GUARD) check(FrameAbi.mfg_guard(ptr, 1));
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
        declare(name, writes, active, body, cName -> FrameAbi.mfg_add(live(), cName, reads, writes));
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
                return FrameAbi.mfg_insert(live(), where, cAnchor, cName, reads, writes);
            }
        });
    }

    private interface Declaration {
        int run(MemorySegment name);
    }

    private void declare(String name, int writes, BooleanSupplier active, Body body, Declaration declaration) {
        Objects.requireNonNull(name, "name");
        Objects.requireNonNull(active, "active");
        Objects.requireNonNull(body, "body");
        try (Arena scratch = Arena.ofConfined()) {
            int id = declaration.run(scratch.allocateFrom(name));
            check(Math.min(id, 0));
            entries.put(id, new Entry(id, name, writes, active, body));
        }
        reorder();
    }

    /** Removes a pass by name. */
    public void remove(String name) {
        try (Arena scratch = Arena.ofConfined()) {
            MemorySegment cName = scratch.allocateFrom(name);
            check(FrameAbi.mfg_remove(live(), cName));
        }
        entries.values().removeIf(entry -> entry.name.equals(name));
        reorder();
    }

    /** Reads the frame order back from the native graph. */
    private void reorder() {
        try (Arena scratch = Arena.ofConfined()) {
            int capacity = entries.size();
            MemorySegment ids = scratch.allocate(I32, Math.max(1, capacity));
            int count = FrameAbi.mfg_order(live(), ids, capacity);
            check(Math.min(count, 0));
            Entry[] next = new Entry[count];
            for (int i = 0; i < count; i++) next[i] = entries.get(ids.getAtIndex(I32, i));
            order = next;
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
        check(FrameAbi.mfg_frame_begin(graph, target));
        try {
            for (Entry entry : order) {
                if (entry.active.getAsBoolean()) run(graph, entry);
            }
        } catch (Throwable t) {
            failure = t;
        }
        try {
            check(FrameAbi.mfg_frame_end(graph));
        } catch (Throwable t) {
            if (failure == null) failure = t;
            else failure.addSuppressed(t);
        }
        if (failure != null) throw rethrow(failure);
    }

    private void run(MemorySegment graph, Entry entry) {
        if (listener != null) listener.before(entry.name);
        check(FrameAbi.mfg_pass_begin(graph, entry.id));
        pass.writes = entry.writes;
        pass.wrote = entry.writes;
        try {
            entry.body.draw(pass);
        } catch (Throwable t) {
            pass.wrote = entry.writes; // how far it got is unknown
            throw t;
        } finally {
            check(FrameAbi.mfg_pass_end(graph, pass.wrote));
        }
        if (GUARD) reportLeaks(graph, entry.name);
        if (listener != null) listener.after(entry.name);
    }

    private void reportLeaks(MemorySegment graph, String name) {
        MemorySegment text = FrameAbi.mfg_leaks(graph);
        String leaks = text.reinterpret(4096).getString(0);
        if (!leaks.isEmpty() && reported.add(name + ": " + leaks)) {
            LOGGER.warn("[stateguard] pass '{}' left: {}", name, leaks);
        }
        for (String left : GlStateGuard.report().split("\n")) {
            if (!left.isEmpty() && reported.add(left)) LOGGER.warn("[stateguard] native pass left: {}", left);
        }
    }

    private void scene(int wants) {
        check(FrameAbi.mfg_scene(live(), wants, sceneOut));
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
            check(FrameAbi.mfg_copies(live(), out));
            return out.toArray(I32);
        }
    }

    /** Bytes of GPU memory the scene copies hold. */
    public long gpuBytes() {
        return FrameAbi.mfg_gpu_bytes(live());
    }

    /** Deletes the scene copies; the GL context must be current once a frame has run. Idempotent. */
    @Override
    public void close() {
        if (ptr == null) return;
        try {
            FrameAbi.mfg_destroy(ptr);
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
            MemorySegment text = FrameAbi.mfg_last_error();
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
