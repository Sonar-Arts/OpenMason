package com.openmason.engine.voxel.terrain;

import com.openmason.engine.cenda.NativeApi;
import com.openmason.engine.voxel.mms.mmsCore.MmsMeshData;
import com.openmason.engine.voxel.mms.mmsCore.MmsUploadBufferPool;
import com.openmason.engine.voxel.mms.mmsCore.MmsVertexFormat;
import com.openmason.engine.vram.VramPolicy;

import java.lang.foreign.Arena;
import java.lang.foreign.FunctionDescriptor;
import java.lang.foreign.MemorySegment;
import java.lang.invoke.MethodHandle;

import static com.openmason.engine.voxel.terrain.MasonTerrain.*;

/**
 * Meshes of one vertex format in regions, one draw call a region ({@code mtr_set}): the host adds meshes, picks each
 * frame's with {@link #begin} and {@link #list}, and draws them all with {@link #draw} as often as it needs. GL thread only.
 */
public final class TerrainMeshes implements AutoCloseable {

    private static final MethodHandle CREATE = API.function("mtr_set_create", FunctionDescriptor.of(ADDR, ADDR, I32, I32, I32));
    private static final MethodHandle DESTROY = API.function("mtr_set_destroy", FunctionDescriptor.ofVoid(ADDR));
    private static final MethodHandle ADD = API.function("mtr_set_add",
        FunctionDescriptor.of(ADDR, ADDR, ADDR, ADDR, ADDR, I32, ADDR, I32));
    private static final MethodHandle REMOVE = API.function("mtr_mesh_remove", FunctionDescriptor.of(I32, ADDR));
    private static final MethodHandle LIST = API.function("mtr_set_list", FunctionDescriptor.of(I32, ADDR, ADDR, I32, ADDR));
    private static final MethodHandle DRAW = API.function("mtr_set_draw", FunctionDescriptor.of(I32, ADDR, ADDR));
    private static final MethodHandle DRAW_ONE = API.function("mtr_mesh_draw", FunctionDescriptor.of(I32, ADDR, ADDR));
    private static final MethodHandle TRIM = API.function("mtr_set_trim", FunctionDescriptor.of(I32, ADDR));
    private static final MethodHandle STATS = API.function("mtr_set_stats_of", FunctionDescriptor.of(I32, ADDR, ADDR));
    private static final MethodHandle INFO = API.function("mtr_mesh_info", FunctionDescriptor.of(I32, ADDR, ADDR));

    /**
     * What a set holds. {@code indices} counts 6 a quad; {@code draws} and {@code commands} are the draw calls and the
     * meshes in them since the last {@link #trim}.
     */
    public record Stats(long bytes, long usedBytes, long indices, long copiedBytes, int regions, int meshes, int draws,
                        int commands) {
    }

    /** One mesh; {@link #close} frees its place. Gone with its set. */
    public final class Mesh implements AutoCloseable {
        private MemorySegment mesh;
        /** The same, for the list: picking thousands a frame follows no more objects than it must. */
        private long address;

        private Mesh(MemorySegment mesh) {
            this.mesh = mesh;
            address = mesh.address();
        }

        /** Whether it can be drawn. */
        public boolean isLive() {
            return mesh != null && ptr != null;
        }

        /** Draws this mesh alone, for state of its own. */
        public void draw() {
            if (!isLive()) return;
            try {
                check((int) DRAW_ONE.invokeExact(mesh, terrain.origin()));
            } catch (Throwable t) {
                throw NativeApi.rethrow(t);
            }
        }

        @Override
        public void close() {
            if (isLive()) {
                try {
                    check((int) REMOVE.invokeExact(mesh));
                } catch (Throwable t) {
                    throw NativeApi.rethrow(t);
                }
            }
            mesh = null;
            address = 0;
        }

        /** First vertex, first index, vertex buffer, index buffer, vertex capacity, origin buffer (tests). */
        long[] info() {
            try (Arena scratch = Arena.ofConfined()) {
                MemorySegment out = scratch.allocate(I64, 6);
                check((int) INFO.invokeExact(mesh, out));
                return out.toArray(I64);
            } catch (Throwable t) {
                throw NativeApi.rethrow(t);
            }
        }
    }

    private final MasonTerrain terrain;
    private final MmsVertexFormat format;
    /** 0: quads without indices of their own. */
    private final int indexBytes;
    private final Arena arena = Arena.ofConfined();
    private final MemorySegment key = arena.allocate(I64, 3);
    private final MemorySegment corner = arena.allocate(I64, 3);
    private final MemorySegment eye = arena.allocate(F64, 3);
    private final MemorySegment stats = arena.allocate(48, 8);
    private MemorySegment ptr;
    private long[] picked = new long[256];
    private int pickedCount;
    private MemorySegment list = MemorySegment.NULL;

    TerrainMeshes(MasonTerrain terrain, MmsVertexFormat format, int indexBytes, VramPolicy.Pool pool) {
        this.terrain = terrain;
        this.format = format;
        this.indexBytes = indexBytes;
        try {
            // The formats' order is the native one; the last argument the pool's.
            ptr = made((MemorySegment) CREATE.invokeExact(terrain.pointer(), format.ordinal(), indexBytes,
                pool.ordinal()));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    public MmsVertexFormat format() {
        return format;
    }

    /**
     * Adds a packed mesh to region ({@code keyX}, {@code keyY}, {@code keyZ}). All meshes of a region share their
     * {@link MmsMeshData#getOriginX origin}.
     */
    public Mesh add(long keyX, long keyY, long keyZ, MmsMeshData mesh) {
        if (mesh.getFormat() != format) {
            throw new IllegalArgumentException("a " + mesh.getFormat() + " mesh cannot join a set of " + format);
        }
        byte[] vertices = mesh.getPackedVertexData();
        byte[] indices = indexBytes == 0 ? new byte[0] : mesh.getPackedIndexData();
        MemorySegment all = MemorySegment.ofBuffer(MmsUploadBufferPool.acquire(vertices.length + indices.length));
        MemorySegment.copy(vertices, 0, all, java.lang.foreign.ValueLayout.JAVA_BYTE, 0, vertices.length);
        MemorySegment.copy(indices, 0, all, java.lang.foreign.ValueLayout.JAVA_BYTE, vertices.length, indices.length);
        return add(keyX, keyY, keyZ, (long) mesh.getOriginX(), (long) mesh.getOriginY(), (long) mesh.getOriginZ(), all,
            mesh.getVertexCount(), all.asSlice(vertices.length), mesh.getIndexCount());
    }

    /** {@link #add(long, long, long, MmsMeshData)} from native memory. Quads (a pulled one counts as 4 vertices) take no indices. */
    public Mesh add(long keyX, long keyY, long keyZ, long originX, long originY, long originZ, MemorySegment vertices,
                    int vertexCount, MemorySegment indices, int indexCount) {
        long needed = (long) vertexCount * format.stride();
        if (vertices.byteSize() < needed) {
            throw new IllegalArgumentException(vertexCount + " vertices need " + needed + " bytes, not " + vertices.byteSize());
        }
        if (indices.byteSize() < (long) indexCount * indexBytes) {
            throw new IllegalArgumentException(indexCount + " indices do not fit " + indices.byteSize() + " bytes");
        }
        terrain.requireGl();
        put(key, keyX, keyY, keyZ);
        put(corner, originX, originY, originZ);
        try {
            return new Mesh(made((MemorySegment) ADD.invokeExact(live(), key, corner, vertices, vertexCount, indices,
                indexCount)));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** Starts picking the meshes {@link #draw} will draw. */
    public void begin() {
        pickedCount = 0;
    }

    public void list(Mesh mesh) {
        if (mesh.address == 0) return;
        if (pickedCount == picked.length) picked = java.util.Arrays.copyOf(picked, pickedCount * 2);
        picked[pickedCount++] = mesh.address;
    }

    /** Ends picking: meshes draw region by region, in the order the regions came. */
    public void end() {
        end(MemorySegment.NULL);
    }

    /** Ends picking: the region nearest to the eye (world blocks) draws first. */
    public void endNearestFirst(double eyeX, double eyeY, double eyeZ) {
        eye.setAtIndex(F64, 0, eyeX);
        eye.setAtIndex(F64, 1, eyeY);
        eye.setAtIndex(F64, 2, eyeZ);
        end(eye);
    }

    private void end(MemorySegment from) {
        if (list.byteSize() < pickedCount * 8L) list = Arena.ofAuto().allocate(I64, picked.length);
        MemorySegment.copy(picked, 0, list, I64, 0, pickedCount);
        try {
            check((int) LIST.invokeExact(live(), list, pickedCount, from));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** Draws the picked meshes; as often as wanted. */
    public void draw() {
        try {
            check((int) DRAW.invokeExact(live(), terrain.origin()));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** Once a frame: frees empty regions, gives unused memory back. */
    public void trim() {
        try {
            check((int) TRIM.invokeExact(live()));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
        terrain.track();
    }

    public Stats stats() {
        try {
            check((int) STATS.invokeExact(live(), stats));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
        return new Stats(stats.get(I64, 0), stats.get(I64, 8), stats.get(I64, 16), stats.get(I64, 24), stats.get(I32, 32),
            stats.get(I32, 36), stats.get(I32, 40), stats.get(I32, 44));
    }

    @Override
    public void close() {
        if (ptr == null) return;
        try {
            DESTROY.invokeExact(ptr);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        } finally {
            ptr = null;
            arena.close();
            terrain.track();
        }
    }

    private MemorySegment live() {
        if (ptr == null) throw new IllegalStateException("the terrain meshes are closed");
        return ptr;
    }

    private static void put(MemorySegment out, long x, long y, long z) {
        out.setAtIndex(I64, 0, x);
        out.setAtIndex(I64, 1, y);
        out.setAtIndex(I64, 2, z);
    }
}
