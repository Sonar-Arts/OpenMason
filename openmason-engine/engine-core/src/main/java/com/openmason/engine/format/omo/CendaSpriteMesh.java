package com.openmason.engine.format.omo;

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
 * FFM symbols of the native sprite mesher ({@code co_sprite_mesh_*} in {@code libcenda_kernels}; contract in
 * {@code cenda/native/kernels/include/cenda/sprite_mesh.h}): sprite pixels to a closed, textured, extruded mesh. Part
 * of the {@code co_*} ABI, so it needs {@link CendaOmo}'s handshake.
 * {@link com.openmason.engine.rendering.sprite.SpriteMesher} is the API.
 *
 * <p>No Java fallback: when the library, the handshake or one of the symbols is missing, {@link #isAvailable()} is
 * false and {@link #unavailableReason()} says why.
 */
public final class CendaSpriteMesh {

    private static final Logger LOGGER = LoggerFactory.getLogger(CendaSpriteMesh.class);

    private static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT;
    private static final ValueLayout.OfLong I64 = ValueLayout.JAVA_LONG;
    private static final ValueLayout.OfFloat F32 = ValueLayout.JAVA_FLOAT;
    private static final AddressLayout ADDR = ValueLayout.ADDRESS;

    /** {@code CO_SPRITE_MESH_NO_MERGE}: one quad per pixel face. */
    public static final int NO_MERGE = 1;

    // co_sprite_mesh_array ids.
    public static final int A_POSITIONS = 0;
    public static final int A_UVS = 1;
    public static final int A_NORMALS = 2;
    public static final int A_INDICES = 3;
    public static final int A_TRI_FACE_IDS = 4;
    public static final int A_QUAD_DIRS = 5;
    public static final int A_QUAD_TEXELS = 6;
    public static final int A_PICTURE = 7;

    // Struct sizes (sprite_mesh.h; static_asserts in sprite_mesh.cpp).
    private static final long PARAMS_BYTES = 32;
    private static final long INFO_BYTES = 72;
    private static final long TRANSITION_BYTES = 48;

    private static final String FAILURE;
    private static final MethodHandle BUILD;
    private static final MethodHandle BUILD_TRANSITION;
    private static final MethodHandle DESTROY;
    private static final MethodHandle INFO_GET;
    private static final MethodHandle ARRAY;
    private static final MethodHandle CENTRE;
    private static final MethodHandle WRITE;

    static {
        String failure = null;
        MethodHandle build = null, transition = null, destroy = null, info = null, array = null, centre = null, write = null;
        if (!CendaOmo.isAvailable()) {
            failure = CendaOmo.unavailableReason();
        } else {
            try {
                Path lib = CendaKernels.libraryPath().orElseThrow();
                SymbolLookup lookup = SymbolLookup.libraryLookup(lib, Arena.global());
                build = handle(lookup, "co_sprite_mesh_build", FunctionDescriptor.of(ADDR, ADDR, I32, I32, ADDR));
                transition = handle(lookup, "co_sprite_mesh_build_transition", FunctionDescriptor.of(ADDR, ADDR, ADDR));
                destroy = handle(lookup, "co_sprite_mesh_destroy", FunctionDescriptor.ofVoid(ADDR));
                info = handle(lookup, "co_sprite_mesh_info_get", FunctionDescriptor.of(I32, ADDR, ADDR));
                array = handle(lookup, "co_sprite_mesh_array", FunctionDescriptor.of(I64, ADDR, I32, ADDR));
                centre = handle(lookup, "co_sprite_mesh_centre", FunctionDescriptor.of(I32, ADDR, I32, I32, F32, F32));
                write = handle(lookup, "co_sprite_mesh_write", FunctionDescriptor.of(ADDR, ADDR, ADDR, ADDR, ADDR, I64));
            } catch (Throwable t) {
                failure = "Cenda sprite mesher failed to load (rebuild with openmason-engine/cenda/build-kernels.sh): "
                    + t.getMessage();
                build = transition = destroy = info = array = centre = write = null;
            }
        }
        if (failure != null) {
            LOGGER.error("Sprite mesher unavailable: {}", failure);
        }
        FAILURE = failure;
        BUILD = build;
        BUILD_TRANSITION = transition;
        DESTROY = destroy;
        INFO_GET = info;
        ARRAY = array;
        CENTRE = centre;
        WRITE = write;
    }

    private CendaSpriteMesh() {
    }

    private static MethodHandle handle(SymbolLookup lookup, String name, FunctionDescriptor fd) {
        return lookup.find(name)
            .map(symbol -> Linker.nativeLinker().downcallHandle(symbol, fd))
            .orElseThrow(() -> new IllegalStateException("library has no symbol " + name));
    }

    /** True when the native sprite mesher is usable. */
    public static boolean isAvailable() {
        return FAILURE == null;
    }

    /** Why the native sprite mesher is unavailable, or null when it is available. */
    public static String unavailableReason() {
        return FAILURE;
    }

    /**
     * How a sprite is laid out: {@code co_sprite_mesh_params}, centred by {@code co_sprite_mesh_centre}.
     *
     * @param pixelSize edge of one texel
     * @param right     shift toward the picture's right
     * @param centerZ   the mid plane
     * @param flags     {@link #NO_MERGE} or 0
     */
    public record Layout(float pixelSize, float depth, float right, float up, float centerZ, int alphaThreshold, int flags) {

        private MemorySegment params(Arena arena, int width, int height) throws Throwable {
            MemorySegment p = arena.allocate(PARAMS_BYTES, 8);
            p.set(F32, 0, pixelSize);
            p.set(F32, 4, pixelSize);
            p.set(F32, 8, depth);
            p.set(F32, 20, centerZ);
            p.set(I32, 24, alphaThreshold);
            p.set(I32, 28, flags);
            int rc = (int) CENTRE.invokeExact(p, width, height, right, up);
            if (rc != 0) throw new IllegalStateException(CendaOmo.lastError());
            return p;
        }
    }

    /**
     * {@code co_sprite_mesh_build}; the caller destroys the mesh.
     *
     * @param argb width x height ARGB pixels, row-major, top row first (only alpha is read)
     * @throws IllegalArgumentException with the native reason for malformed input
     * @throws IllegalStateException    when the native mesher is unavailable
     */
    public static MemorySegment build(int[] argb, int width, int height, Layout layout) {
        requireAvailable();
        long pixels = (long) Math.max(0, width) * Math.max(0, height);
        if (argb != null && argb.length < pixels) {
            throw new IllegalArgumentException("argb holds " + argb.length + " pixels, " + width + " x " + height
                + " needs " + pixels);
        }
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment px = argb == null || pixels == 0 ? MemorySegment.NULL
                : arena.allocateFrom(I32, argb);
            return made((MemorySegment) BUILD.invokeExact(px, width, height, layout.params(arena, width, height)));
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /**
     * {@code co_sprite_mesh_build_transition}: the mesh and picture of {@code from} turning into {@code to}; the caller
     * destroys the mesh.
     *
     * @param starts when each texel of the canvas (the larger width x the larger height) begins to turn
     * @param length how long each takes
     */
    public static MemorySegment buildTransition(int[] from, int fromWidth, int fromHeight, int[] to, int toWidth,
                                                int toHeight, float[] starts, float length, Layout layout) {
        requireAvailable();
        int width = Math.max(fromWidth, toWidth), height = Math.max(fromHeight, toHeight);
        if (from.length != fromWidth * fromHeight || to.length != toWidth * toHeight || starts.length != width * height) {
            throw new IllegalArgumentException("pixels or starts do not fit the sprites' sizes");
        }
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment t = arena.allocate(TRANSITION_BYTES, 8);
            t.set(ADDR, 0, arena.allocateFrom(I32, from));
            t.set(ADDR, 8, arena.allocateFrom(I32, to));
            t.set(I32, 16, fromWidth);
            t.set(I32, 20, fromHeight);
            t.set(I32, 24, toWidth);
            t.set(I32, 28, toHeight);
            t.set(ADDR, 32, arena.allocateFrom(F32, starts));
            t.set(F32, 40, length);
            return made((MemorySegment) BUILD_TRANSITION.invokeExact(t, layout.params(arena, width, height)));
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    private static MemorySegment made(MemorySegment mesh) {
        if (mesh.equals(MemorySegment.NULL)) throw new IllegalArgumentException(CendaOmo.lastError());
        return mesh;
    }

    public static void destroy(MemorySegment mesh) {
        try {
            DESTROY.invokeExact(mesh);
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /** {@code co_sprite_mesh_info}'s numbers. */
    public record Info(int width, int height, int opaquePixels, int[] directionQuads, float[] boundsMin, float[] boundsMax) {
    }

    public static Info info(MemorySegment mesh) {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment info = arena.allocate(INFO_BYTES, 8);
            int rc = (int) INFO_GET.invokeExact(mesh, info);
            if (rc != 0) throw new IllegalStateException("co_sprite_mesh_info_get: " + CendaOmo.lastError());
            return new Info(info.get(I32, 0), info.get(I32, 4), info.get(I32, 8), info.asSlice(24, 24).toArray(I32),
                info.asSlice(48, 12).toArray(F32), info.asSlice(60, 12).toArray(F32));
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /** {@code co_sprite_mesh_write}: the mesh as {@code .omo} bytes, with its picture. */
    public static byte[] write(MemorySegment mesh, String name, String renderLayer, byte[] png) {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment as = name == null ? MemorySegment.NULL : arena.allocateFrom(name);
            MemorySegment bytes = (MemorySegment) WRITE.invokeExact(mesh, as, arena.allocateFrom(renderLayer),
                arena.allocateFrom(ValueLayout.JAVA_BYTE, png), (long) png.length);
            if (bytes.equals(MemorySegment.NULL)) throw new IllegalArgumentException(CendaOmo.lastError());
            try {
                long size = (long) CendaOmo.BYTES_SIZE.invokeExact(bytes);
                return ((MemorySegment) CendaOmo.BYTES_DATA.invokeExact(bytes)).reinterpret(size).toArray(ValueLayout.JAVA_BYTE);
            } finally {
                CendaOmo.BYTES_DESTROY.invokeExact(bytes);
            }
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    public static float[] floats(MemorySegment mesh, int which) {
        return array(mesh, which).toArray(F32);
    }

    public static int[] ints(MemorySegment mesh, int which) {
        return array(mesh, which).toArray(I32);
    }

    private static MemorySegment array(MemorySegment mesh, int which) {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment ptr = arena.allocate(ADDR);
            long n = (long) ARRAY.invokeExact(mesh, which, ptr);
            if (n < 0) throw new IllegalStateException("co_sprite_mesh_array(" + which + "): " + CendaOmo.lastError());
            return ptr.get(ADDR, 0).reinterpret(4 * n);
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    private static void requireAvailable() {
        if (FAILURE != null) throw new IllegalStateException("Cenda sprite mesher unavailable: " + FAILURE);
    }

    private static RuntimeException rethrow(Throwable t) {
        return com.openmason.engine.cenda.NativeApi.rethrow(t);
    }
}
