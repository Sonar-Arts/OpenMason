package com.openmason.engine.ui.paint;

import com.openmason.engine.cenda.NativeLibraryLocator;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.lang.foreign.Arena;
import java.lang.foreign.FunctionDescriptor;
import java.lang.foreign.Linker;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.SymbolLookup;
import java.lang.foreign.ValueLayout;
import java.lang.invoke.MethodHandle;
import java.lang.ref.Cleaner;
import java.nio.file.Path;
import java.util.List;
import java.util.Optional;

/**
 * MasonPaint: Open Mason's native painting library ({@code libmason_paint}, the {@code mp_*} C ABI in
 * {@code mason/paint.h}, OpenMason #4). It is Skia, the exact build Skija links, so what it paints matches the
 * Java raster reference pixel for pixel. Its own library, loaded only by hosts that paint: the engine's core
 * native library carries no Skia.
 *
 * <p>This class is the binding: the library search, the {@code mp_abi_version} handshake and the surface
 * handles. Nothing paints through it in production yet; the native UI runtime (OpenMason #5) builds on it.
 *
 * <p>Search order: {@code -Dmason.paint.path}, {@code MASON_PAINT_PATH}, the build folders, then the copy
 * packaged in this module's jar ({@code natives/<platform>/}). When the library is missing or fails the
 * handshake, {@link #isAvailable()} is false and {@link #unavailableReason()} says why.
 */
public final class MasonPaint {

    private static final Logger LOGGER = LoggerFactory.getLogger(MasonPaint.class);

    /** Must equal {@code MP_ABI_VERSION} in mason/paint.h. */
    static final int EXPECTED_ABI = 1;

    private static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT;
    private static final ValueLayout.OfLong I64 = ValueLayout.JAVA_LONG;
    private static final java.lang.foreign.AddressLayout ADDR = ValueLayout.ADDRESS;

    static final NativeLibraryLocator.Spec LIBRARY = new NativeLibraryLocator.Spec(
        "mason_paint", "mason.paint.path", "MASON_PAINT_PATH",
        List.of(
            "openmason-engine/cenda/build/release/native/paint/",
            "openmason-engine/cenda/build/debug/native/paint/",
            "../openmason-engine/cenda/build/release/native/paint/",
            "../openmason-engine/cenda/build/debug/native/paint/",
            "cenda/build/release/native/paint/",
            // an engine module's own directory (openmason-engine/engine-*)
            "../cenda/build/release/native/paint/",
            "../cenda/build/debug/native/paint/",
            // openmason-engine/samples/*
            "../../cenda/build/release/native/paint/"),
        MasonPaint.class::getResourceAsStream);

    private static final Cleaner CLEANER = Cleaner.create();

    private static final String FAILURE;
    private static final int MILESTONE;
    private static final String RELEASE;
    private static final MethodHandle LAST_ERROR;
    private static final MethodHandle RASTER_CREATE;
    private static final MethodHandle SURFACE_DESTROY;
    private static final MethodHandle SURFACE_INFO;
    private static final MethodHandle SURFACE_CLEAR;
    private static final MethodHandle SURFACE_DRAW_PICTURE;
    private static final MethodHandle SURFACE_FLUSH;
    private static final MethodHandle SURFACE_READ_PIXELS;
    private static final MethodHandle GL_CONTEXT_CREATE;
    private static final MethodHandle GL_CONTEXT_DESTROY;
    private static final MethodHandle GL_CONTEXT_RESET;
    private static final MethodHandle GL_SURFACE_WRAP;

    static {
        String failure = null;
        int milestone = 0;
        String release = "";
        MethodHandle[] h = new MethodHandle[12];
        try {
            Path lib = NativeLibraryLocator.locate(LIBRARY);
            if (lib == null) {
                failure = "MasonPaint library not found (searched -Dmason.paint.path, MASON_PAINT_PATH, the build "
                    + "folders and the copy packaged in engine-ui); build it with openmason-engine/cenda "
                    + "(cmake --build --preset release --target mason_paint)";
            } else {
                Linker linker = Linker.nativeLinker();
                SymbolLookup lookup = SymbolLookup.libraryLookup(lib, Arena.global());
                int have = (int) handle(linker, lookup, "mp_abi_version", FunctionDescriptor.of(I32)).invokeExact();
                if (have != EXPECTED_ABI) {
                    failure = "MasonPaint at " + lib + " has ABI " + have + " (expected " + EXPECTED_ABI + "); rebuild it";
                } else {
                    milestone = (int) handle(linker, lookup, "mp_skia_milestone", FunctionDescriptor.of(I32)).invokeExact();
                    release = string((MemorySegment) handle(linker, lookup, "mp_skia_release",
                        FunctionDescriptor.of(ADDR)).invokeExact());
                    h[0] = handle(linker, lookup, "mp_last_error", FunctionDescriptor.of(ADDR));
                    h[1] = handle(linker, lookup, "mp_raster_create", FunctionDescriptor.of(ADDR, I32, I32));
                    h[2] = handle(linker, lookup, "mp_surface_destroy", FunctionDescriptor.ofVoid(ADDR));
                    h[3] = handle(linker, lookup, "mp_surface_info", FunctionDescriptor.of(I32, ADDR, ADDR, ADDR, ADDR, ADDR));
                    h[4] = handle(linker, lookup, "mp_surface_clear", FunctionDescriptor.of(I32, ADDR, I32));
                    h[5] = handle(linker, lookup, "mp_surface_draw_picture", FunctionDescriptor.of(I32, ADDR, ADDR, I64));
                    h[6] = handle(linker, lookup, "mp_surface_flush", FunctionDescriptor.of(I32, ADDR));
                    h[7] = handle(linker, lookup, "mp_surface_read_pixels", FunctionDescriptor.of(I64, ADDR, ADDR, I64));
                    h[8] = handle(linker, lookup, "mp_gl_context_create", FunctionDescriptor.of(ADDR, ADDR));
                    h[9] = handle(linker, lookup, "mp_gl_context_destroy", FunctionDescriptor.ofVoid(ADDR));
                    h[10] = handle(linker, lookup, "mp_gl_context_reset", FunctionDescriptor.of(I32, ADDR));
                    h[11] = handle(linker, lookup, "mp_gl_surface_wrap", FunctionDescriptor.of(ADDR, ADDR, I32, I32, I32, I32));
                    LOGGER.info("MasonPaint (ABI {}, Skia {}) loaded from {}", have, release, lib);
                }
            }
        } catch (Throwable t) {
            failure = "MasonPaint failed to load: " + t;
            h = new MethodHandle[12];
        }
        if (failure != null) {
            LOGGER.warn("Native painting unavailable: {}", failure);
        }
        FAILURE = failure;
        MILESTONE = milestone;
        RELEASE = release;
        LAST_ERROR = h[0];
        RASTER_CREATE = h[1];
        SURFACE_DESTROY = h[2];
        SURFACE_INFO = h[3];
        SURFACE_CLEAR = h[4];
        SURFACE_DRAW_PICTURE = h[5];
        SURFACE_FLUSH = h[6];
        SURFACE_READ_PIXELS = h[7];
        GL_CONTEXT_CREATE = h[8];
        GL_CONTEXT_DESTROY = h[9];
        GL_CONTEXT_RESET = h[10];
        GL_SURFACE_WRAP = h[11];
    }

    private MasonPaint() {
    }

    private static MethodHandle handle(Linker linker, SymbolLookup lookup, String name, FunctionDescriptor fd) {
        return lookup.find(name)
            .map(symbol -> linker.downcallHandle(symbol, fd))
            .orElseThrow(() -> new IllegalStateException("MasonPaint symbol missing: " + name));
    }

    /** True when the library loaded and passed its handshake. */
    public static boolean isAvailable() {
        return FAILURE == null;
    }

    /** Why {@link #isAvailable()} is false, or null. */
    public static String unavailableReason() {
        return FAILURE;
    }

    /** Where the library would be loaded from, for diagnostics. */
    public static Optional<Path> libraryPath() {
        return Optional.ofNullable(NativeLibraryLocator.locate(LIBRARY));
    }

    /** Skia's milestone inside the library (143 for the build Skija 0.143 links); 0 when unavailable. */
    public static int skiaMilestone() {
        return MILESTONE;
    }

    /** The pinned Skia build, e.g. {@code m143-da51f0d60e-5}; "" when unavailable. */
    public static String skiaRelease() {
        return RELEASE;
    }

    private static void requireAvailable() {
        if (FAILURE != null) throw new IllegalStateException("MasonPaint unavailable: " + FAILURE);
    }

    private static String lastError() {
        try {
            return string((MemorySegment) LAST_ERROR.invokeExact());
        } catch (Throwable t) {
            return "unknown error";
        }
    }

    private static String string(MemorySegment cString) {
        if (cString == null || cString.equals(MemorySegment.NULL)) return "";
        return cString.reinterpret(Long.MAX_VALUE).getString(0);
    }

    private static RuntimeException rethrow(Throwable t) {
        if (t instanceof RuntimeException r) return r;
        if (t instanceof Error e) throw e;
        return new IllegalStateException(t);
    }

    private static void check(long rc, String what) {
        if (rc >= 0) return;
        String message = what + ": " + lastError();
        if (rc == -1) throw new IllegalArgumentException(message);
        throw new IllegalStateException(message);
    }

    private static final class Handle implements Runnable {
        private MemorySegment address;
        private final MethodHandle destroy;

        Handle(MemorySegment address, MethodHandle destroy) {
            this.address = address;
            this.destroy = destroy;
        }

        @Override
        public void run() {
            MemorySegment a = address;
            address = null;
            if (a != null && !a.equals(MemorySegment.NULL)) {
                try {
                    destroy.invokeExact(a);
                } catch (Throwable ignored) {
                    // best effort at shutdown
                }
            }
        }

        MemorySegment get(String what) {
            if (address == null) throw new IllegalStateException(what + " is closed");
            return address;
        }
    }

    /**
     * A surface Skia paints on. Raster surfaces are 8-bit premultiplied N32, untagged: the format of every Masonry
     * raster baseline. One thread at a time; close it (a GL surface with its context current).
     */
    public static final class Surface implements AutoCloseable {

        private final Handle handle;
        private final Cleaner.Cleanable cleanable;
        private final int width;
        private final int height;

        private Surface(MemorySegment address, int width, int height, boolean cleanerBackstop) {
            this.handle = new Handle(address, SURFACE_DESTROY);
            // A GL surface must die on the GL thread, so only raster surfaces get the unreachable-object backstop.
            this.cleanable = cleanerBackstop ? CLEANER.register(this, handle) : null;
            this.width = width;
            this.height = height;
        }

        /** A raster surface cleared to transparent. */
        public static Surface raster(int width, int height) {
            requireAvailable();
            try {
                MemorySegment s = (MemorySegment) RASTER_CREATE.invokeExact(width, height);
                if (s.equals(MemorySegment.NULL)) throw new IllegalArgumentException(lastError());
                return new Surface(s, width, height, true);
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        public int width() {
            return width;
        }

        public int height() {
            return height;
        }

        /** True when a pixel of {@link #readPixels()} is stored B, G, R, A (N32 on Linux and Windows; macOS is R, G, B, A). */
        public boolean isBgra() {
            try (Arena arena = Arena.ofConfined()) {
                MemorySegment bgra = arena.allocate(I32);
                check((int) SURFACE_INFO.invokeExact(handle.get("surface"), MemorySegment.NULL, MemorySegment.NULL,
                    MemorySegment.NULL, bgra), "mp_surface_info");
                return bgra.get(I32, 0) != 0;
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /** Fills the surface with an unpremultiplied {@code 0xAARRGGBB} colour. */
        public void clear(int argb) {
            try {
                check((int) SURFACE_CLEAR.invokeExact(handle.get("surface"), argb), "mp_surface_clear");
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /** Plays a serialized picture (Skija {@code Picture.serializeToData()}, same Skia milestone) at the origin. */
        public void drawPicture(byte[] skp) {
            try (Arena arena = Arena.ofConfined()) {
                MemorySegment data = arena.allocate(Math.max(1, skp.length));
                MemorySegment.copy(skp, 0, data, ValueLayout.JAVA_BYTE, 0, skp.length);
                check((int) SURFACE_DRAW_PICTURE.invokeExact(handle.get("surface"), data, (long) skp.length),
                    "mp_surface_draw_picture");
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /** Submits pending GL work; nothing to do for a raster surface. */
        public void flush() {
            try {
                check((int) SURFACE_FLUSH.invokeExact(handle.get("surface")), "mp_surface_flush");
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /** The pixels, top row first, 4 bytes each, premultiplied, in N32 order ({@link #isBgra()}). */
        public byte[] readPixels() {
            long bytes = (long) width * height * 4;
            try (Arena arena = Arena.ofConfined()) {
                MemorySegment out = arena.allocate(bytes);
                check((long) SURFACE_READ_PIXELS.invokeExact(handle.get("surface"), out, bytes), "mp_surface_read_pixels");
                return out.toArray(ValueLayout.JAVA_BYTE);
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /** Premultiplied pixels, top-down, packed {@code 0xRRGGBBAA} whatever the storage order. */
        public int[] premultipliedRgba() {
            byte[] raw = readPixels();
            boolean bgra = isBgra();
            int[] out = new int[width * height];
            for (int p = 0, i = 0; p < out.length; p++, i += 4) {
                int c0 = raw[i] & 0xFF, c2 = raw[i + 2] & 0xFF;
                out[p] = (bgra ? c2 : c0) << 24 | (raw[i + 1] & 0xFF) << 16 | (bgra ? c0 : c2) << 8 | (raw[i + 3] & 0xFF);
            }
            return out;
        }

        @Override
        public void close() {
            if (cleanable != null) cleanable.clean();
            else handle.run();
        }
    }

    /**
     * Skia's GPU context over the GL context current on the calling thread. Every GL entry point is resolved
     * through the host's proc-address function. Use and close it on that thread, after its surfaces.
     */
    public static final class GlContext implements AutoCloseable {

        private final Handle handle;

        private GlContext(MemorySegment address) {
            this.handle = new Handle(address, GL_CONTEXT_DESTROY);
        }

        /**
         * @param getProcAddress a native {@code void (*(*)(const char*))(void)}: GLFW's {@code glfwGetProcAddress}
         */
        public static GlContext create(MemorySegment getProcAddress) {
            requireAvailable();
            try {
                MemorySegment c = (MemorySegment) GL_CONTEXT_CREATE.invokeExact(getProcAddress);
                if (c.equals(MemorySegment.NULL)) throw new IllegalStateException(lastError());
                return new GlContext(c);
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /** Tells Skia the host changed GL state behind its back. */
        public void reset() {
            try {
                check((int) GL_CONTEXT_RESET.invokeExact(handle.get("GL context")), "mp_gl_context_reset");
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        /** Wraps a framebuffer (0 = the window) as RGBA8 / sRGB with an 8-bit stencil. */
        public Surface wrap(int width, int height, int framebuffer, boolean topLeft) {
            try {
                MemorySegment s = (MemorySegment) GL_SURFACE_WRAP.invokeExact(handle.get("GL context"), width, height,
                    framebuffer, topLeft ? 1 : 0);
                if (s.equals(MemorySegment.NULL)) throw new IllegalStateException(lastError());
                return new Surface(s, width, height, false);
            } catch (Throwable t) {
                throw rethrow(t);
            }
        }

        @Override
        public void close() {
            handle.run();
        }
    }
}
