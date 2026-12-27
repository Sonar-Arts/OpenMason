package com.openmason.engine.ui.paint;

import com.openmason.engine.cenda.NativeLibraryLocator;

import org.lwjgl.opengl.GL;
import org.lwjgl.system.FunctionProvider;

import java.lang.foreign.Arena;
import java.lang.foreign.FunctionDescriptor;
import java.lang.foreign.Linker;
import java.lang.foreign.MemoryLayout;
import java.lang.foreign.MemorySegment;
import java.lang.invoke.MethodHandle;
import java.lang.invoke.MethodHandles;
import java.lang.invoke.MethodType;
import java.lang.ref.Cleaner;
import java.nio.file.Path;
import java.util.Objects;
import java.util.Optional;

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

    public static Optional<Path> libraryPath() {
        return Optional.ofNullable(NativeLibraryLocator.locate(Mp.LIBRARY));
    }

    /** Skia's milestone, e.g. 145. */
    public static int skiaMilestone() {
        return Mp.integer(() -> (int) Mp.SKIA_MILESTONE.invokeExact());
    }

    /** The pinned Skia build, e.g. {@code m145-f2bc5d570a}. */
    public static String skiaRelease() {
        return Mp.string(Mp.object(() -> (MemorySegment) Mp.SKIA_RELEASE.invokeExact()));
    }

    /** A function of the library outside {@code mp_*}: the UI runtime's {@code mui_*} (mason/ui.h). */
    public static MethodHandle function(String name, MemoryLayout result, MemoryLayout... args) {
        return Mp.of(name, result, args);
    }

    /** Frees a surface or context once. */
    private static final class Handle implements Runnable {
        private MemorySegment address;
        private final Mp.VoidCall destroy;

        Handle(MemorySegment address, MethodHandle destroy) {
            this.address = address;
            this.destroy = () -> { destroy.invokeExact(address); };
        }

        @Override
        public synchronized void run() {
            if (address != null) {
                address = null;
                Mp.run(destroy);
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

        private Surface(MemorySegment address, int width, int height, boolean cleanerBackstop) {
            this.handle = new Handle(address, Mp.SURFACE_DESTROY);
            // A GL surface must die on the GL thread, so only raster surfaces get the unreachable-object backstop.
            this.cleanable = cleanerBackstop ? CLEANER.register(this, handle) : null;
            this.width = width;
            this.height = height;
        }

        /** A transparent {@code width x height} raster surface (N32 premultiplied, untagged). */
        public static Surface raster(int width, int height) {
            MemorySegment s = Mp.object(() -> (MemorySegment) Mp.RASTER_CREATE.invokeExact(width, height));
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
            return info(3) != 0;
        }

        /** Bytes from one row to the next in {@link #pixelAddress()} (0 for a GL surface). */
        public int rowBytes() {
            return info(2);
        }

        private int info(int index) {
            try (Arena arena = Arena.ofConfined()) {
                MemorySegment out = arena.allocate(Mp.I32, 4);
                Mp.check(() -> (int) Mp.SURFACE_INFO.invokeExact(address(), out, out.asSlice(4), out.asSlice(8),
                    out.asSlice(12)));
                return out.getAtIndex(Mp.I32, index);
            }
        }

        /** Address of a raster surface's live pixels, valid until {@link #close}. */
        public long pixelAddress() {
            MemorySegment p = Mp.object(() -> (MemorySegment) Mp.SURFACE_PIXELS.invokeExact(address()));
            if (p.equals(MemorySegment.NULL)) {
                throw new IllegalStateException("a GL surface has no pixels in memory");
            }
            return p.address();
        }

        /** One pixel of a raster surface as unpremultiplied {@code 0xAARRGGBB}. */
        public int colorAt(int x, int y) {
            return Mp.integer(() -> (int) Mp.SURFACE_COLOR_AT.invokeExact(address(), x, y));
        }

        /** Fills the whole surface with an unpremultiplied {@code 0xAARRGGBB}, replacing what was there. */
        public void clear(int argb) {
            Mp.check(() -> (int) Mp.SURFACE_CLEAR.invokeExact(address(), argb));
        }

        /** Submits pending GL work; nothing to do for a raster surface. */
        public void flush() {
            Mp.check(() -> (int) Mp.SURFACE_FLUSH.invokeExact(address()));
        }

        /** Top row first, 4 bytes each, premultiplied, in {@link #isBgra} order. */
        public byte[] readPixels() {
            long bytes = (long) width * height * 4;
            try (Arena arena = Arena.ofConfined()) {
                MemorySegment out = arena.allocate(bytes);
                Mp.checked((long) Mp.SURFACE_READ_PIXELS.invokeExact(address(), out, bytes));
                return out.toArray(Mp.I8);
            } catch (Throwable t) {
                throw Mp.rethrow(t);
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
            } else {
                handle.run();
            }
        }
    }

    /** Skia over the GL context current on this thread. GL thread only. */
    public static final class GlContext implements AutoCloseable {

        private final Handle handle;

        private GlContext(MemorySegment address) {
            this.handle = new Handle(address, Mp.GL_CONTEXT_DESTROY);
        }

        /** Over the GL context current on this thread, its functions resolved as LWJGL resolves them. */
        public static GlContext current() {
            FunctionProvider functions = Objects.requireNonNull(GL.getFunctionProvider(), "OpenGL is not loaded");
            try (Arena arena = Arena.ofConfined()) {
                MethodHandle find = MethodHandles.lookup().bind(new GlLookup(functions), "find",
                    MethodType.methodType(MemorySegment.class, MemorySegment.class));
                MemorySegment stub = Linker.nativeLinker().upcallStub(find, FunctionDescriptor.of(Mp.ADDR, Mp.ADDR), arena);
                MemorySegment c = Mp.object(() -> (MemorySegment) Mp.GL_CONTEXT_CREATE.invokeExact(stub));
                if (c.equals(MemorySegment.NULL)) {
                    throw new IllegalStateException(Mp.lastError());
                }
                return new GlContext(c);
            } catch (ReflectiveOperationException e) {
                throw new IllegalStateException(e);
            }
        }

        /** Skia asks for each GL function by name while a context is created; none may throw through native code. */
        private record GlLookup(FunctionProvider functions) {
            MemorySegment find(MemorySegment name) {
                try {
                    return MemorySegment.ofAddress(functions.getFunctionAddress(Mp.string(name)));
                } catch (Throwable t) {
                    return MemorySegment.NULL;
                }
            }
        }

        MemorySegment address() {
            return handle.get("GL context");
        }

        /** Tells Skia the host changed GL state behind its back. */
        public void reset() {
            Mp.check(() -> (int) Mp.GL_CONTEXT_RESET.invokeExact(address()));
        }

        /** The GL context is already gone: forgets every GL object without touching GL, then closes. */
        public void abandon() {
            Mp.run(() -> { Mp.GL_CONTEXT_ABANDON.invokeExact(address()); });
            close();
        }

        /** Draws into {@code framebuffer} (0 = the window); {@code topLeft} false = GL's own bottom-left origin. */
        public Surface wrap(int width, int height, int framebuffer, boolean topLeft) {
            MemorySegment s = Mp.object(() -> (MemorySegment) Mp.GL_SURFACE_WRAP.invokeExact(address(), width, height,
                framebuffer, topLeft ? 1 : 0));
            if (s.equals(MemorySegment.NULL)) {
                throw new IllegalStateException(Mp.lastError());
            }
            return new Surface(s, width, height, false);
        }

        /** Close its surfaces and borrowed images first, with the GL context current. */
        @Override
        public void close() {
            handle.run();
        }
    }
}
