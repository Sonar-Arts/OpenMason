package com.openmason.engine.ui.paint;

import com.openmason.engine.cenda.NativeLibraryLocator;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.lang.foreign.AddressLayout;
import java.lang.foreign.Arena;
import java.lang.foreign.FunctionDescriptor;
import java.lang.foreign.Linker;
import java.lang.foreign.MemoryLayout;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.SymbolLookup;
import java.lang.foreign.ValueLayout;
import java.lang.invoke.MethodHandle;
import java.lang.invoke.MethodHandles;
import java.lang.invoke.MethodType;
import java.nio.file.Path;
import java.util.List;

/** The {@code mp_*} functions of mason/paint.h: library loading, the ABI handshake and one handle per function. */
final class Mp {

    private static final Logger LOGGER = LoggerFactory.getLogger(MasonPaint.class);

    /** Must equal {@code MP_ABI_VERSION} in mason/paint.h. */
    static final int EXPECTED_ABI = 3;

    static final ValueLayout.OfByte I8 = ValueLayout.JAVA_BYTE;
    static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT;
    static final ValueLayout.OfLong I64 = ValueLayout.JAVA_LONG;
    static final ValueLayout.OfFloat F32 = ValueLayout.JAVA_FLOAT;
    static final AddressLayout ADDR = ValueLayout.ADDRESS;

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
        resource -> Mp.class.getResourceAsStream("/" + resource));

    private static final Linker LINKER = Linker.nativeLinker();
    private static final SymbolLookup LOOKUP;
    /** Why the library is unusable, or null. */
    static final String FAILURE;

    static {
        SymbolLookup lookup = null;
        String failure = null;
        try {
            Path lib = NativeLibraryLocator.locate(LIBRARY);
            if (lib == null) {
                failure = "MasonPaint library not found (searched -Dmason.paint.path, MASON_PAINT_PATH, the build "
                    + "folders and the copy packaged in engine-ui); build it with openmason-engine/cenda "
                    + "(cmake --build --preset release --target mason_paint)";
            } else {
                lookup = SymbolLookup.libraryLookup(lib, Arena.global());
                int have = (int) LINKER.downcallHandle(lookup.findOrThrow("mp_abi_version"),
                    FunctionDescriptor.of(I32)).invokeExact();
                if (have != EXPECTED_ABI) {
                    failure = "MasonPaint at " + lib + " has ABI " + have + " (expected " + EXPECTED_ABI + "); rebuild it";
                } else {
                    LOGGER.info("MasonPaint (ABI {}) loaded from {}", have, lib);
                }
            }
        } catch (Throwable t) {
            failure = "MasonPaint failed to load: " + t;
        }
        if (failure != null) {
            LOGGER.warn("Native painting unavailable: {}", failure);
        }
        LOOKUP = failure == null ? lookup : null;
        FAILURE = failure;
    }

    static final MethodHandle LAST_ERROR = of("mp_last_error", ADDR);

    static final MethodHandle RASTER_CREATE = of("mp_raster_create", ADDR, I32, I32);
    static final MethodHandle SURFACE_DESTROY = of("mp_surface_destroy", null, ADDR);
    static final MethodHandle SURFACE_INFO = of("mp_surface_info", I32, ADDR, ADDR, ADDR, ADDR, ADDR);
    static final MethodHandle SURFACE_CLEAR = of("mp_surface_clear", I32, ADDR, I32);
    static final MethodHandle SURFACE_READ_PIXELS = of("mp_surface_read_pixels", I64, ADDR, ADDR, I64);
    static final MethodHandle SURFACE_COLOR_AT = of("mp_surface_color_at", I32, ADDR, I32, I32);
    static final MethodHandle GL_LOAD = of("mp_gl_load", I32, ADDR);
    static final MethodHandle GL_CONTEXT_CREATE = of("mp_gl_context_create", ADDR, ADDR, I32);
    static final MethodHandle GL_CONTEXT_DESTROY = of("mp_gl_context_destroy", null, ADDR);
    static final MethodHandle GL_CONTEXT_ABANDON = of("mp_gl_context_abandon", null, ADDR);
    static final MethodHandle GL_FRAME_CREATE = of("mp_gl_frame_create", ADDR, ADDR);
    static final MethodHandle GL_FRAME_DESTROY = of("mp_gl_frame_destroy", null, ADDR);
    static final MethodHandle GL_FRAME_BEGIN = of("mp_gl_frame_begin", ADDR, ADDR, ADDR);
    static final MethodHandle GL_FRAME_END = of("mp_gl_frame_end", I32, ADDR);

    static final MethodHandle OBJECT_DESTROY = of("mp_object_destroy", null, ADDR);
    static final MethodHandle IMAGE_FROM_PIXELS = of("mp_image_from_pixels", ADDR, ADDR, I32, I32, I64, I32);
    static final MethodHandle IMAGE_FROM_ENCODED = of("mp_image_from_encoded", ADDR, ADDR, I64);
    static final MethodHandle IMAGE_FROM_OMT = of("mp_image_from_omt", ADDR, ADDR, I64);
    static final MethodHandle IMAGE_SIZE = of("mp_image_size", I32, ADDR, ADDR, ADDR);
    static final MethodHandle TYPEFACE_FROM_DATA = of("mp_typeface_from_data", ADDR, ADDR, I64);
    static final MethodHandle FONT_CREATE = of("mp_font_create", ADDR, ADDR, F32);
    static final MethodHandle PATH_CREATE = of("mp_path_create", ADDR, ADDR, I32, ADDR, I32);
    static final MethodHandle SHADER_IMAGE = of("mp_shader_image", ADDR, ADDR, I32, I32, I32, ADDR);
    static final MethodHandle EFFECT_CREATE = of("mp_effect_create", ADDR, ADDR, I32);
    static final MethodHandle EFFECT_UNIFORM_SIZE = of("mp_effect_uniform_size", I32, ADDR);
    static final MethodHandle SHADER_EFFECT = of("mp_shader_effect", ADDR, ADDR, ADDR, I32, ADDR);

    static final MethodHandle SAVE = of("mp_save", I32, ADDR);
    static final MethodHandle SAVE_LAYER = of("mp_save_layer", I32, ADDR, ADDR, ADDR);
    static final MethodHandle SAVE_COUNT = of("mp_save_count", I32, ADDR);
    static final MethodHandle RESTORE_TO = of("mp_restore_to", null, ADDR, I32);
    static final MethodHandle TRANSLATE = of("mp_translate", null, ADDR, F32, F32);
    static final MethodHandle SCALE = of("mp_scale", null, ADDR, F32, F32);
    static final MethodHandle ROTATE = of("mp_rotate", null, ADDR, F32);
    static final MethodHandle CLIP_RECT = of("mp_clip_rect", null, ADDR, F32, F32, F32, F32, I32);
    static final MethodHandle CLIP_RRECT = of("mp_clip_rrect", null, ADDR, ADDR, ADDR, I32);
    static final MethodHandle CLIP_PATH = of("mp_clip_path", null, ADDR, ADDR, I32);
    static final MethodHandle CLIP_BOUNDS = of("mp_clip_bounds", null, ADDR, ADDR);
    static final MethodHandle DRAW_RECT = of("mp_draw_rect", null, ADDR, F32, F32, F32, F32, ADDR);
    static final MethodHandle DRAW_RRECT = of("mp_draw_rrect", null, ADDR, ADDR, ADDR, ADDR);
    static final MethodHandle DRAW_CIRCLE = of("mp_draw_circle", null, ADDR, F32, F32, F32, ADDR);
    static final MethodHandle DRAW_ARC = of("mp_draw_arc", null, ADDR, F32, F32, F32, F32, F32, F32, I32, ADDR);
    static final MethodHandle DRAW_PATH = of("mp_draw_path", null, ADDR, ADDR, ADDR);
    static final MethodHandle DRAW_IMAGE = of("mp_draw_image", null, ADDR, ADDR, ADDR, ADDR, I32, ADDR);
    static final MethodHandle DRAW_GL_TEXTURE = of("mp_draw_gl_texture", null, ADDR, I32, I32, I32, I32, ADDR, ADDR, I32);

    static final MethodHandle DRAW_STONE = of("mp_draw_stone", null, ADDR, ADDR, F32, ADDR);
    static final MethodHandle DRAW_HUD_FRAME = of("mp_draw_hud_frame", null, ADDR, ADDR, I32, F32);
    static final MethodHandle DRAW_HUD_VEIL = of("mp_draw_hud_veil", null, ADDR, ADDR, F32);
    static final MethodHandle DRAW_SYMBOL = of("mp_draw_symbol", null, ADDR, I32, ADDR, I32);
    static final MethodHandle DRAW_LABEL = of("mp_draw_label", null, ADDR, ADDR, I32, F32, F32, ADDR, I32, I32, I32, I32, F32);
    static final MethodHandle LABEL_WIDTH = of("mp_label_width", F32, ADDR, ADDR, I32);
    static final MethodHandle DRAW_BADGE = of("mp_draw_badge", null, ADDR, ADDR, ADDR, ADDR, I32, I32);
    static final MethodHandle BADGE_WIDTH = of("mp_badge_width", F32, ADDR, ADDR, ADDR, I32, I32);
    static final MethodHandle DRAW_BUTTON = of("mp_draw_button", null, ADDR, ADDR, ADDR, F32, I32, ADDR, I32);
    static final MethodHandle DRAW_STAT_ROW = of("mp_draw_stat_row", null, ADDR, ADDR, ADDR, F32, ADDR, I32, I32);
    static final MethodHandle DRAW_VIGNETTES = of("mp_draw_vignettes", null, ADDR, F32, F32, ADDR, ADDR, ADDR, I32);
    static final MethodHandle CAP_VIGNETTES = of("mp_cap_vignettes", null, ADDR, I32);
    static final MethodHandle DRAW_LETTERBOX = of("mp_draw_letterbox", null, ADDR, F32, F32, F32, F32, I32);
    static final MethodHandle LETTERBOX_HEIGHT = of("mp_letterbox_height", F32, F32, F32, F32);

    private Mp() {
    }

    /** The handle of {@code name}; without the library, one that throws why. */
    static MethodHandle of(String name, MemoryLayout result, MemoryLayout... args) {
        FunctionDescriptor fd = result == null ? FunctionDescriptor.ofVoid(args) : FunctionDescriptor.of(result, args);
        if (LOOKUP != null) {
            return LINKER.downcallHandle(LOOKUP.findOrThrow(name), fd);
        }
        MethodType type = fd.toMethodType();
        MethodHandle fail = MethodHandles.throwException(type.returnType(), IllegalStateException.class)
            .bindTo(new IllegalStateException("MasonPaint unavailable: " + FAILURE));
        return MethodHandles.dropArguments(fail, 0, type.parameterList());
    }

    // ── calls ───────────────────────────────────────────────────────────────

    @FunctionalInterface
    interface VoidCall {
        void invoke() throws Throwable;
    }

    @FunctionalInterface
    interface IntCall {
        int invoke() throws Throwable;
    }

    @FunctionalInterface
    interface AddressCall {
        MemorySegment invoke() throws Throwable;
    }

    static void run(VoidCall c) {
        try {
            c.invoke();
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    @FunctionalInterface
    interface FloatCall {
        float invoke() throws Throwable;
    }

    static float number(FloatCall c) {
        try {
            return c.invoke();
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    static int integer(IntCall c) {
        try {
            return c.invoke();
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /** A constructor call: the new object, or NULL ({@link #lastError} says why). */
    static MemorySegment object(AddressCall c) {
        try {
            return c.invoke();
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /** Throws when the call returns an {@code MP_ERR_*}. */
    static void check(IntCall c) {
        checked(integer(c));
    }

    static long checked(long rc) {
        if (rc == -1) {
            throw new IllegalArgumentException(lastError());
        }
        if (rc < 0) {
            throw new IllegalStateException(lastError());
        }
        return rc;
    }

    /** A constructor of (bytes, i64 length). */
    static MemorySegment withBytes(byte[] data, MethodHandle constructor) {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment bytes = copy(arena, data);
            return object(() -> (MemorySegment) constructor.invokeExact(bytes, (long) data.length));
        }
    }

    /** A constructor of (bytes, i32 length). */
    static MemorySegment withBytes32(byte[] data, MethodHandle constructor) {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment bytes = copy(arena, data);
            return object(() -> (MemorySegment) constructor.invokeExact(bytes, data.length));
        }
    }

    static MemorySegment copy(Arena arena, byte[] data) {
        MemorySegment out = arena.allocate(Math.max(1, data.length));
        MemorySegment.copy(data, 0, out, I8, 0, data.length);
        return out;
    }

    static void destroyObject(MemorySegment address) {
        run(() -> { OBJECT_DESTROY.invokeExact(address); });
    }

    static String lastError() {
        return string(object(() -> (MemorySegment) LAST_ERROR.invokeExact()));
    }

    static String string(MemorySegment cString) {
        return cString.equals(MemorySegment.NULL) ? "" : cString.reinterpret(Long.MAX_VALUE).getString(0);
    }

    static RuntimeException rethrow(Throwable t) {
        if (t instanceof RuntimeException r) {
            return r;
        }
        if (t instanceof Error e) {
            throw e;
        }
        return new IllegalStateException(t);
    }
}
