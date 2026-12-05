package com.openmason.engine.format.omo;

import com.openmason.engine.cenda.CendaKernels;
import com.openmason.engine.rendering.sprite.SpriteMesh;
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
 * FFM binding of the native sprite mesher ({@code co_sprite_mesh_*} in {@code libcenda_kernels}; contract in
 * {@code cenda/native/kernels/include/cenda/sprite_mesh.h}): sprite pixels to a closed, textured, extruded mesh. Part
 * of the {@code co_*} ABI, so it needs {@link CendaOmo}'s handshake. All meshing is native; this class marshals.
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
    private static final int A_POSITIONS = 0;
    private static final int A_UVS = 1;
    private static final int A_NORMALS = 2;
    private static final int A_INDICES = 3;
    private static final int A_TRI_FACE_IDS = 4;
    private static final int A_QUAD_DIRS = 5;
    private static final int A_QUAD_TEXELS = 6;

    // Struct sizes (sprite_mesh.h; static_asserts in sprite_mesh.cpp).
    private static final long PARAMS_BYTES = 32;
    private static final long INFO_BYTES = 72;

    private static final String FAILURE;
    private static final MethodHandle BUILD;
    private static final MethodHandle DESTROY;
    private static final MethodHandle INFO_GET;
    private static final MethodHandle ARRAY;

    static {
        String failure = null;
        MethodHandle build = null, destroy = null, info = null, array = null;
        if (!CendaOmo.isAvailable()) {
            failure = CendaOmo.unavailableReason();
        } else {
            try {
                Path lib = CendaKernels.libraryPath().orElseThrow();
                SymbolLookup lookup = SymbolLookup.libraryLookup(lib, Arena.global());
                build = handle(lookup, "co_sprite_mesh_build", FunctionDescriptor.of(ADDR, ADDR, I32, I32, ADDR));
                destroy = handle(lookup, "co_sprite_mesh_destroy", FunctionDescriptor.ofVoid(ADDR));
                info = handle(lookup, "co_sprite_mesh_info_get", FunctionDescriptor.of(I32, ADDR, ADDR));
                array = handle(lookup, "co_sprite_mesh_array", FunctionDescriptor.of(I64, ADDR, I32, ADDR));
            } catch (Throwable t) {
                failure = "Cenda sprite mesher failed to load (rebuild with openmason-engine/cenda/build-kernels.sh): "
                    + t.getMessage();
                build = destroy = info = array = null;
            }
        }
        if (failure != null) {
            LOGGER.error("Sprite mesher unavailable: {}", failure);
        }
        FAILURE = failure;
        BUILD = build;
        DESTROY = destroy;
        INFO_GET = info;
        ARRAY = array;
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
     * {@code co_sprite_mesh_build} + every array (see sprite_mesh.h for the layout and quad rules).
     *
     * @param argb   width x height ARGB pixels, row-major, top row first (only alpha is read)
     * @param origin {@code originX, originY, centerZ}: the image's left edge (seen from the -Z front; columns run
     *               toward -X), its bottom edge, the mid plane (front at centerZ - depth/2)
     * @param flags  {@link #NO_MERGE} or 0
     * @throws IllegalArgumentException with the native reason for malformed input
     * @throws IllegalStateException    when the native mesher is unavailable
     */
    public static SpriteMesh build(int[] argb, int width, int height, float pixelSizeX, float pixelSizeY, float depth,
                                   float originX, float originY, float centerZ, int alphaThreshold, int flags) {
        if (FAILURE != null) throw new IllegalStateException("Cenda sprite mesher unavailable: " + FAILURE);
        long pixels = (long) Math.max(0, width) * Math.max(0, height);
        if (argb != null && argb.length < pixels) {
            throw new IllegalArgumentException("argb holds " + argb.length + " pixels, " + width + " x " + height
                + " needs " + pixels);
        }
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment px = argb == null || pixels == 0 ? MemorySegment.NULL
                : arena.allocateFrom(I32, argb);
            MemorySegment p = arena.allocate(PARAMS_BYTES, 8);
            p.set(F32, 0, pixelSizeX);
            p.set(F32, 4, pixelSizeY);
            p.set(F32, 8, depth);
            p.set(F32, 12, originX);
            p.set(F32, 16, originY);
            p.set(F32, 20, centerZ);
            p.set(I32, 24, alphaThreshold);
            p.set(I32, 28, flags);
            MemorySegment mesh = (MemorySegment) BUILD.invokeExact(px, width, height, p);
            if (mesh.equals(MemorySegment.NULL)) {
                throw new IllegalArgumentException("co_sprite_mesh_build: " + CendaOmo.lastError());
            }
            try {
                MemorySegment info = arena.allocate(INFO_BYTES, 8);
                int rc = (int) INFO_GET.invokeExact(mesh, info);
                if (rc != 0) throw new IllegalStateException("co_sprite_mesh_info_get: " + CendaOmo.lastError());
                MemorySegment ptr = arena.allocate(ADDR);
                return new SpriteMesh(info.get(I32, 0), info.get(I32, 4), info.get(I32, 8),
                    floats(mesh, A_POSITIONS, ptr), floats(mesh, A_UVS, ptr), floats(mesh, A_NORMALS, ptr),
                    ints(mesh, A_INDICES, ptr), ints(mesh, A_TRI_FACE_IDS, ptr), ints(mesh, A_QUAD_DIRS, ptr),
                    ints(mesh, A_QUAD_TEXELS, ptr),
                    new float[]{info.get(F32, 48), info.get(F32, 52), info.get(F32, 56)},
                    new float[]{info.get(F32, 60), info.get(F32, 64), info.get(F32, 68)});
            } finally {
                DESTROY.invokeExact(mesh);
            }
        } catch (RuntimeException e) {
            throw e;
        } catch (Throwable t) {
            throw new IllegalStateException(t);
        }
    }

    private static MemorySegment borrow(MemorySegment mesh, int which, MemorySegment ptr, long[] count, long bytes)
        throws Throwable {
        long n = (long) ARRAY.invokeExact(mesh, which, ptr);
        if (n < 0) throw new IllegalStateException("co_sprite_mesh_array(" + which + "): " + CendaOmo.lastError());
        count[0] = n;
        MemorySegment data = ptr.get(ADDR, 0);
        return n == 0 ? MemorySegment.NULL : data.reinterpret(n * bytes);
    }

    private static float[] floats(MemorySegment mesh, int which, MemorySegment ptr) throws Throwable {
        long[] n = new long[1];
        MemorySegment s = borrow(mesh, which, ptr, n, 4);
        return n[0] == 0 ? new float[0] : s.toArray(F32);
    }

    private static int[] ints(MemorySegment mesh, int which, MemorySegment ptr) throws Throwable {
        long[] n = new long[1];
        MemorySegment s = borrow(mesh, which, ptr, n, 4);
        return n[0] == 0 ? new int[0] : s.toArray(I32);
    }
}
