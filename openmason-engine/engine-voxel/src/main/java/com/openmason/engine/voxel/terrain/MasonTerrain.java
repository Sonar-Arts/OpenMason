package com.openmason.engine.voxel.terrain;

import com.openmason.engine.cenda.NativeApi;
import com.openmason.engine.diagnostics.GpuMemoryTracker;
import com.openmason.engine.rendering.CendaRender;
import com.openmason.engine.rendering.RenderOrigin;
import com.openmason.engine.util.EngineProperties;
import com.openmason.engine.voxel.mms.mmsCore.MmsQuadCodec;
import com.openmason.engine.voxel.mms.mmsCore.MmsVertexFormat;
import com.openmason.engine.vram.VramPolicy;
import org.joml.Matrix4fc;

import java.lang.foreign.AddressLayout;
import java.lang.foreign.Arena;
import java.lang.foreign.FunctionDescriptor;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;
import java.lang.invoke.MethodHandle;

/**
 * The context of the native terrain pass: the upload ring, the shared quad indices and the memory account of the
 * {@link TerrainCubes}, {@link TerrainNodes} and {@link TerrainMeshes} made from it. {@link #shared()} is the one a game
 * renders with.
 *
 * <p>The host binds the shader, its uniforms and the depth, blend and cull state, and calls a draw; the pass binds
 * everything else and leaves vertex array 0, texture unit 0 and no buffer texture on
 * {@link MmsQuadCodec#QUAD_TEXTURE_UNIT}. Meshes are placed relative to {@link RenderOrigin} at every draw.
 *
 * <p>{@code -Dopenmason.sparse=off} grows buffers by copying, {@code -Dopenmason.stagingring=off} uploads without the
 * mapped ring. GL thread only.
 */
public final class MasonTerrain implements AutoCloseable {

    /** Must equal {@code MTR_ABI_VERSION} in terrain.h (build-kernels.sh greps this spelling). */
    static final int EXPECTED_ABI = 2;

    static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT;
    static final ValueLayout.OfLong I64 = ValueLayout.JAVA_LONG;
    static final ValueLayout.OfFloat F32 = ValueLayout.JAVA_FLOAT;
    static final ValueLayout.OfDouble F64 = ValueLayout.JAVA_DOUBLE;
    static final AddressLayout ADDR = ValueLayout.ADDRESS;

    static final NativeApi API = NativeApi.open("Mason terrain", "mtr_abi_version", EXPECTED_ABI);
    private static final MethodHandle LAST_ERROR = API.function("mtr_last_error", FunctionDescriptor.of(ADDR));
    private static final MethodHandle CREATE = API.function("mtr_context_create", FunctionDescriptor.of(ADDR, I32, I32));
    private static final MethodHandle DESTROY = API.function("mtr_context_destroy", FunctionDescriptor.ofVoid(ADDR));
    private static final MethodHandle BYTES = API.function("mtr_context_bytes", FunctionDescriptor.of(I32, ADDR, ADDR));

    private static final int SPARSE = 1, STAGING = 2, DRY = 4;

    private static MasonTerrain shared;

    private final Arena arena = Arena.ofConfined();
    private final MemorySegment bytes = arena.allocate(I64, 2);
    private final MemorySegment origin = arena.allocate(I64, 3);
    private final boolean dry;
    private MemorySegment ptr;
    private boolean glReady;
    private long trackedMeshes, trackedRing;

    /** Whether the native pass can be used at all (the library is there and fits). */
    public static boolean isAvailable() {
        return API.available();
    }

    /** The context of this process's renderer, made on first use. */
    public static MasonTerrain shared() {
        if (shared == null || shared.ptr == null) shared = create();
        return shared;
    }

    /** A context of its own. Close it after everything made from it. */
    public static MasonTerrain create() {
        return create(!EngineProperties.isOff("sparse"), !EngineProperties.isOff("stagingring"));
    }

    static MasonTerrain create(boolean sparse, boolean staging) {
        return new MasonTerrain((sparse ? SPARSE : 0) | (staging ? STAGING : 0));
    }

    /**
     * A context that only does the bookkeeping, without GL: what meshes would cost with sparse buffers (64 KiB pages) or
     * with ones that grow by copying.
     */
    public static MasonTerrain dry(boolean sparse) {
        return new MasonTerrain((sparse ? SPARSE : 0) | DRY);
    }

    private MasonTerrain(int flags) {
        API.require();
        dry = (flags & DRY) != 0;
        try {
            ptr = made((MemorySegment) CREATE.invokeExact(flags, MmsQuadCodec.QUAD_TEXTURE_UNIT));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    public TerrainCubes createCubes(TerrainCubes.Settings settings) {
        return new TerrainCubes(this, settings);
    }

    /** @see TerrainNodes */
    public TerrainNodes createNodes(float fadePerSecond, float holdSeconds) {
        return new TerrainNodes(this, fadePerSecond, holdSeconds);
    }

    /** A set of meshes of one format, their memory sized for {@code pool}; 16-bit indices unless the format is pulled. */
    public TerrainMeshes createMeshes(MmsVertexFormat format, VramPolicy.Pool pool) {
        return new TerrainMeshes(this, format, format.indexStride(), pool);
    }

    /** A set of quads of four vertices (0,1,2) (0,2,3) without indices. */
    public TerrainMeshes createQuads(MmsVertexFormat format, VramPolicy.Pool pool) {
        return new TerrainMeshes(this, format, 0, pool);
    }

    /** GPU memory of every mesh: committed pages, or whole buffers where nothing is sparse. */
    public long meshBytes() {
        measure();
        return bytes.getAtIndex(I64, 0);
    }

    /** Frees what the context itself holds. */
    @Override
    public void close() {
        if (ptr == null) return;
        try {
            DESTROY.invokeExact(ptr);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        } finally {
            ptr = null;
            GpuMemoryTracker tracker = GpuMemoryTracker.getInstance();
            tracker.untrack(GpuMemoryTracker.Category.CHUNK_MESH, trackedMeshes);
            tracker.untrack(GpuMemoryTracker.Category.OTHER, trackedRing);
            arena.close();
            if (shared == this) shared = null;
        }
    }

    // ---- for the package ----

    MemorySegment pointer() {
        if (ptr == null) throw new IllegalStateException("the terrain context is closed");
        return ptr;
    }

    /** Before the first call that uploads. */
    void requireGl() {
        if (glReady || dry) return;
        CendaRender.requireGl();
        glReady = true;
    }

    /** The current {@link RenderOrigin}. */
    MemorySegment origin() {
        origin.setAtIndex(I64, 0, RenderOrigin.blockX());
        origin.setAtIndex(I64, 1, RenderOrigin.blockY());
        origin.setAtIndex(I64, 2, RenderOrigin.blockZ());
        return origin;
    }

    /** Brings {@link GpuMemoryTracker} up to date. */
    void track() {
        if (dry || ptr == null) return;
        measure();
        trackedMeshes = track(GpuMemoryTracker.Category.CHUNK_MESH, trackedMeshes, bytes.getAtIndex(I64, 0));
        trackedRing = track(GpuMemoryTracker.Category.OTHER, trackedRing, bytes.getAtIndex(I64, 1));
    }

    private static long track(GpuMemoryTracker.Category category, long before, long now) {
        if (now > before) GpuMemoryTracker.getInstance().track(category, now - before);
        if (now < before) GpuMemoryTracker.getInstance().untrack(category, before - now);
        return now;
    }

    private void measure() {
        try {
            check((int) BYTES.invokeExact(pointer(), bytes));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** Column-major, as GL takes it. */
    static void put(MemorySegment out, long offset, Matrix4fc m) {
        for (int c = 0; c < 4; c++) {
            for (int r = 0; r < 4; r++) out.set(F32, offset + (c * 4L + r) * 4, m.get(c, r));
        }
    }

    static int check(int result) {
        if (result < 0) throw new IllegalStateException(lastError());
        return result;
    }

    static MemorySegment made(MemorySegment object) {
        if (object.equals(MemorySegment.NULL)) throw new IllegalStateException(lastError());
        return object;
    }

    static String lastError() {
        try {
            return NativeApi.text((MemorySegment) LAST_ERROR.invokeExact());
        } catch (Throwable t) {
            return "unknown error";
        }
    }
}
