package com.openmason.engine.ui.paint;

import com.openmason.engine.ui.abi.PaintAbi;

import org.lwjgl.opengl.GL;
import org.lwjgl.system.FunctionProvider;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.ref.Cleaner;
import java.util.Objects;
import java.util.function.Consumer;
import java.util.function.Function;

/**
 * MasonPaint: Open Mason's native painting library ({@code libmason_paint}, the {@code mp_*} C ABI in
 * {@code mason/paint.h}, OpenMason #4, #5). It is Skia, so everything the UI paints goes through one Skia in one
 * process. Its own library, loaded only by hosts that paint: the engine's core native library carries no Skia.
 *
 * <p>This class holds the library's state and its drawing targets; {@link Canvas} draws on them, and
 * {@link Image}, {@link Font}, {@link Shader} and the rest are what drawings refer to.
 *
 * <p>Search order: {@code -Dmason.paint.path}, {@code MASON_PAINT_PATH}, the build folders, then the copy packaged in
 * this module's jar ({@code natives/<platform>/}). When the library is missing or fails its {@code mp_abi_version}
 * handshake, {@link #isAvailable()} is false, {@link #unavailableReason()} says why and every use throws it.
 */
public final class MasonPaint {

    private static final Cleaner CLEANER = Cleaner.create();

    private MasonPaint() {
    }

    public static boolean isAvailable() {
        return Mp.FAILURE == null;
    }

    /** Why the library is unusable, or null when it is available. */
    public static String unavailableReason() {
        return Mp.FAILURE;
    }

    /** Frees a surface, context or frame once. */
    private static final class Handle implements Runnable {
        private MemorySegment address;
        private final Consumer<MemorySegment> destroy;

        Handle(MemorySegment address, Consumer<MemorySegment> destroy) {
            this.address = address;
            this.destroy = destroy;
        }

        @Override
        public synchronized void run() {
            MemorySegment a = address;
            if (a != null) {
                address = null;
                destroy.accept(a);
            }
        }

        MemorySegment get(String what) {
            MemorySegment a = address;
            if (a == null) {
                throw new IllegalStateException(what + " is closed");
            }
            return a;
        }
    }

    /** A drawing target: pixels in memory, or a GL framebuffer. One thread at a time. */
    public static final class Surface implements AutoCloseable {

        private final Handle handle;
        private final Cleaner.Cleanable cleanable;
        private final int width;
        private final int height;
        private Canvas canvas;

        /** @param owned false: a {@link GlFrame}'s, which frees it */
        private Surface(MemorySegment address, int width, int height, boolean owned) {
            this.handle = new Handle(address, PaintAbi::mp_surface_destroy);
            this.cleanable = owned ? CLEANER.register(this, handle) : null;
            this.width = width;
            this.height = height;
        }

        /** A transparent {@code width x height} raster surface (N32 premultiplied, untagged). */
        public static Surface raster(int width, int height) {
            MemorySegment s = PaintAbi.mp_raster_create(width, height);
            if (s.equals(MemorySegment.NULL)) {
                throw new IllegalArgumentException(Mp.lastError());
            }
            return new Surface(s, width, height, true);
        }

        MemorySegment address() {
            return handle.get("surface");
        }

        /** The surface's canvas, always the same one. */
        public Canvas canvas() {
            if (canvas == null) {
                canvas = new Canvas(this);
            }
            return canvas;
        }

        public int width() {
            return width;
        }

        public int height() {
            return height;
        }

        /** True when pixels are stored B, G, R, A (Linux, Windows); false for R, G, B, A (macOS). */
        public boolean isBgra() {
            try (Arena arena = Arena.ofConfined()) {
                MemorySegment bgra = arena.allocate(Mp.I32);
                Mp.checked(PaintAbi.mp_surface_info(address(), MemorySegment.NULL, MemorySegment.NULL, MemorySegment.NULL, bgra));
                return bgra.get(Mp.I32, 0) != 0;
            }
        }

        /** One pixel of a raster surface as unpremultiplied {@code 0xAARRGGBB}. */
        public int colorAt(int x, int y) {
            return PaintAbi.mp_surface_color_at(address(), x, y);
        }

        /** Fills the whole surface with an unpremultiplied {@code 0xAARRGGBB}, replacing what was there. */
        public void clear(int argb) {
            Mp.checked(PaintAbi.mp_surface_clear(address(), argb));
        }

        /** Top row first, 4 bytes each, premultiplied, in {@link #isBgra} order. */
        public byte[] readPixels() {
            long bytes = (long) width * height * 4;
            try (Arena arena = Arena.ofConfined()) {
                MemorySegment out = arena.allocate(bytes);
                Mp.checked(PaintAbi.mp_surface_read_pixels(address(), out, bytes));
                return out.toArray(Mp.I8);
            }
        }

        /** {@link #readPixels} as {@code 0xRRGGBBAA}, still premultiplied. */
        public int[] premultipliedRgba() {
            byte[] raw = readPixels();
            boolean bgra = isBgra();
            int[] out = new int[width * height];
            for (int p = 0, i = 0; p < out.length; p++, i += 4) {
                int c0 = raw[i] & 0xFF;
                int c2 = raw[i + 2] & 0xFF;
                out[p] = (bgra ? c2 : c0) << 24 | (raw[i + 1] & 0xFF) << 16 | (bgra ? c0 : c2) << 8 | (raw[i + 3] & 0xFF);
            }
            return out;
        }

        @Override
        public void close() {
            if (cleanable != null) {
                cleanable.clean();
            }
        }
    }

    /** Looks up the GL functions the library itself calls, as LWJGL finds them. A {@link GlContext} does it, too. */
    public static void loadGl() {
        withGlFunctions(find -> {
            Mp.checked(PaintAbi.mp_gl_load(find));
            return null;
        });
    }

    private static <T> T withGlFunctions(Function<MemorySegment, T> use) {
        FunctionProvider functions = Objects.requireNonNull(GL.getFunctionProvider(), "OpenGL is not loaded");
        try (Arena arena = Arena.ofConfined()) {
            return use.apply(PaintAbi.mp_gl_get_proc.pointer(new GlLookup(functions)::find, arena));
        }
    }

    /** Finds a GL function by its name; none may throw through native code. */
    private record GlLookup(FunctionProvider functions) {
        MemorySegment find(MemorySegment name) {
            try {
                return MemorySegment.ofAddress(functions.getFunctionAddress(Mp.string(name)));
            } catch (Throwable t) {
                return MemorySegment.NULL;
            }
        }
    }

    /** Skia over the GL context current on this thread. GL thread only. The host's GL state survives every call. */
    public static final class GlContext implements AutoCloseable {

        private final Handle handle;

        private GlContext(MemorySegment address) {
            this.handle = new Handle(address, PaintAbi::mp_gl_context_destroy);
        }

        /** @param report print what a frame leaves bound (a debug aid) */
        public static GlContext current(boolean report) {
            MemorySegment c = withGlFunctions(find ->
                PaintAbi.mp_gl_context_create(find, report ? 1 : 0));
            if (c.equals(MemorySegment.NULL)) {
                throw new IllegalStateException(Mp.lastError());
            }
            return new GlContext(c);
        }

        public GlFrame frame() {
            return new GlFrame(PaintAbi.mp_gl_frame_create(handle.get("GL context")));
        }

        /** The GL context is already gone: forgets every GL object without touching GL. Then close frames and context as usual. */
        public void abandon() {
            PaintAbi.mp_gl_context_abandon(handle.get("GL context"));
        }

        /** Close its frames first, with the GL context current. */
        @Override
        public void close() {
            handle.run();
        }
    }

    /** Paints on one framebuffer of the host after another. */
    public static final class GlFrame implements AutoCloseable {

        private final Handle handle;
        private Surface surface;

        private GlFrame(MemorySegment address) {
            this.handle = new Handle(address, PaintAbi::mp_gl_frame_destroy);
        }

        /**
         * The canvas until {@link #end}; nothing is cleared.
         *
         * @param framebuffer 0 = the window
         * @param topLeft     false = rows as GL stores them, the lowest first
         * @param restore     the GL state of now is there again after the frame; else it is reset to the game's baseline
         */
        public Canvas begin(int framebuffer, int width, int height, boolean topLeft, boolean restore) {
            MemorySegment target = Scratch.get().floats;
            target.setAtIndex(Mp.I32, 0, framebuffer);
            target.setAtIndex(Mp.I32, 1, width);
            target.setAtIndex(Mp.I32, 2, height);
            target.setAtIndex(Mp.I32, 3, topLeft ? 1 : 0);
            target.setAtIndex(Mp.I32, 4, restore ? 0 : 1);
            MemorySegment s = PaintAbi.mp_gl_frame_begin(handle.get("GL frame"), target);
            if (s.equals(MemorySegment.NULL)) {
                throw new IllegalStateException(Mp.lastError());
            }
            if (surface == null || !surface.address().equals(s) || surface.width != width || surface.height != height) {
                surface = new Surface(s, width, height, false);
            }
            return surface.canvas();
        }

        /** Also after drawing failed. */
        public void end() {
            Mp.checked(PaintAbi.mp_gl_frame_end(handle.get("GL frame")));
        }

        /** Before the framebuffer painted on last goes. */
        @Override
        public void close() {
            handle.run();
        }
    }
}
