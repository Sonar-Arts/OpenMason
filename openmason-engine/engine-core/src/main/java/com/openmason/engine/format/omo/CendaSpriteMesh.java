package com.openmason.engine.format.omo;

import com.openmason.engine.abi.ModelAbi;
import com.openmason.engine.abi.SpriteMeshAbi;
import com.openmason.engine.abi.SpriteMeshAbi.co_sprite_mesh_info;
import com.openmason.engine.abi.SpriteMeshAbi.co_sprite_mesh_params;
import com.openmason.engine.abi.SpriteMeshAbi.co_sprite_transition;
import com.openmason.engine.cenda.NativeApi;

import java.lang.foreign.AddressLayout;
import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;

/**
 * FFM symbols of the native sprite mesher ({@code co_sprite_mesh_*} in {@code libcenda_kernels}; contract in
 * {@code cenda/native/kernels/include/cenda/sprite_mesh.h}): sprite pixels to a closed, textured, extruded mesh. Part
 * of the {@code co_*} ABI, so it needs that one's handshake.
 * {@link com.openmason.engine.rendering.sprite.SpriteMesher} is the API.
 *
 * <p>No Java fallback: when the library, the handshake or one of the symbols is missing, {@link #isAvailable()} is
 * false and {@link #unavailableReason()} says why.
 */
public final class CendaSpriteMesh {

    private static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT;
    private static final ValueLayout.OfFloat F32 = ValueLayout.JAVA_FLOAT;
    private static final AddressLayout ADDR = ValueLayout.ADDRESS;

    /** {@code CO_SPRITE_MESH_NO_MERGE}: one quad per pixel face. */
    public static final int NO_MERGE = SpriteMeshAbi.CO_SPRITE_MESH_NO_MERGE;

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
    private static final long PARAMS_BYTES = co_sprite_mesh_params.BYTES;
    private static final long INFO_BYTES = co_sprite_mesh_info.BYTES;
    private static final long TRANSITION_BYTES = 48;

    private static final String FAILURE = ModelAbi.API.failure();

    private CendaSpriteMesh() {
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

        private MemorySegment params(Arena arena, int width, int height) {
            MemorySegment p = arena.allocate(PARAMS_BYTES, 8);
            co_sprite_mesh_params.set_pixel_size_x(p, pixelSize);
            co_sprite_mesh_params.set_pixel_size_y(p, pixelSize);
            co_sprite_mesh_params.set_depth(p, depth);
            co_sprite_mesh_params.set_center_z(p, centerZ);
            co_sprite_mesh_params.set_alpha_threshold(p, alphaThreshold);
            co_sprite_mesh_params.set_flags(p, flags);
            int rc = SpriteMeshAbi.co_sprite_mesh_centre(p, width, height, right, up);
            if (rc != 0) throw new IllegalStateException(lastError());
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
            return made(SpriteMeshAbi.co_sprite_mesh_build(px, width, height, layout.params(arena, width, height)));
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
            co_sprite_transition.set_from(t, arena.allocateFrom(I32, from));
            co_sprite_transition.set_to(t, arena.allocateFrom(I32, to));
            co_sprite_transition.set_from_width(t, fromWidth);
            co_sprite_transition.set_from_height(t, fromHeight);
            co_sprite_transition.set_to_width(t, toWidth);
            co_sprite_transition.set_to_height(t, toHeight);
            co_sprite_transition.set_starts(t, arena.allocateFrom(F32, starts));
            co_sprite_transition.set_length(t, length);
            return made(SpriteMeshAbi.co_sprite_mesh_build_transition(t, layout.params(arena, width, height)));
        }
    }

    private static MemorySegment made(MemorySegment mesh) {
        if (mesh.equals(MemorySegment.NULL)) throw new IllegalArgumentException(lastError());
        return mesh;
    }

    public static void destroy(MemorySegment mesh) {
        SpriteMeshAbi.co_sprite_mesh_destroy(mesh);
    }

    /** {@code co_sprite_mesh_info}'s numbers. */
    public record Info(int width, int height, int opaquePixels, int[] directionQuads, float[] boundsMin, float[] boundsMax) {
    }

    public static Info info(MemorySegment mesh) {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment info = arena.allocate(INFO_BYTES, 8);
            int rc = SpriteMeshAbi.co_sprite_mesh_info_get(mesh, info);
            if (rc != 0) throw new IllegalStateException("co_sprite_mesh_info_get: " + lastError());
            return new Info(co_sprite_mesh_info.get_width(info), co_sprite_mesh_info.get_height(info), co_sprite_mesh_info.get_opaque_pixels(info), info.asSlice(24, 24).toArray(I32),
                info.asSlice(48, 12).toArray(F32), info.asSlice(60, 12).toArray(F32));
        }
    }

    /** {@code co_sprite_mesh_write}: the mesh as {@code .omo} bytes, with its picture. */
    public static byte[] write(MemorySegment mesh, String name, String renderLayer, byte[] png) {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment as = name == null ? MemorySegment.NULL : arena.allocateFrom(name);
            MemorySegment bytes = SpriteMeshAbi.co_sprite_mesh_write(mesh, as, arena.allocateFrom(renderLayer),
                arena.allocateFrom(ValueLayout.JAVA_BYTE, png), (long) png.length);
            if (bytes.equals(MemorySegment.NULL)) throw new IllegalArgumentException(lastError());
            try {
                long size = ModelAbi.co_bytes_size(bytes);
                return (ModelAbi.co_bytes_data(bytes)).reinterpret(size).toArray(ValueLayout.JAVA_BYTE);
            } finally {
                ModelAbi.co_bytes_destroy(bytes);
            }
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
            long n = SpriteMeshAbi.co_sprite_mesh_array(mesh, which, ptr);
            if (n < 0) throw new IllegalStateException("co_sprite_mesh_array(" + which + "): " + lastError());
            return ptr.get(ADDR, 0).reinterpret(4 * n);
        }
    }

    private static void requireAvailable() {
        if (FAILURE != null) throw new IllegalStateException("Cenda sprite mesher unavailable: " + FAILURE);
    }

    private static String lastError() {
        return NativeApi.text(ModelAbi.co_last_error());
    }
}
