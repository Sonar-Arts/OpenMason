package com.openmason.engine.voxel.terrain;

import com.openmason.engine.cenda.NativeApi;
import com.openmason.engine.voxel.world.LodMesh;
import org.joml.Matrix4fc;

import java.lang.foreign.Arena;
import java.lang.foreign.FunctionDescriptor;
import java.lang.foreign.MemorySegment;
import java.lang.invoke.MethodHandle;

import static com.openmason.engine.voxel.terrain.MasonTerrain.*;

/**
 * The octree LOD's node meshes ({@code mtr_nodes}): shown nodes fade in, hidden ones stay until what replaces them is
 * there, and the solid ones draw in one call. Once a frame {@link #view}, then for terrain and water
 * {@link #drawSolid} (as often as wanted: a depth pass) and {@link #drawFading}. GL thread only.
 */
public final class TerrainNodes implements AutoCloseable {

    private static final MethodHandle CREATE = API.function("mtr_nodes_create", FunctionDescriptor.of(ADDR, ADDR, F32, F32));
    private static final MethodHandle DESTROY = API.function("mtr_nodes_destroy", FunctionDescriptor.ofVoid(ADDR));
    private static final MethodHandle CLEAR = API.function("mtr_nodes_clear", FunctionDescriptor.of(I32, ADDR));
    private static final MethodHandle SHOW = API.function("mtr_nodes_show", FunctionDescriptor.of(I32, ADDR, ADDR, I32));
    private static final MethodHandle HIDE = API.function("mtr_nodes_hide", FunctionDescriptor.of(I32, ADDR, I32, I64, I64, I64));
    private static final MethodHandle VIEW = API.function("mtr_nodes_view", FunctionDescriptor.of(I32, ADDR, ADDR, ADDR, F32, I32));
    private static final MethodHandle DRAW_SOLID = API.function("mtr_nodes_draw_solid", FunctionDescriptor.of(I32, ADDR, I32));
    private static final MethodHandle DRAW_FADING = API.function("mtr_nodes_draw_fading",
        FunctionDescriptor.of(I32, ADDR, I32, I32));
    private static final MethodHandle STATS = API.function("mtr_nodes_stats_of", FunctionDescriptor.of(I32, ADDR, ADDR));

    private static final int LEVELS = 17;

    /** What a node's mesh holds, in the native order ({@code MTR_NODES_*}). */
    public enum Layer {
        TERRAIN,
        WATER
    }

    /** {@code drawn} (terrain) and {@code culled} count the last view's nodes, {@code draws} its draw calls. */
    public record Stats(long bytes, long usedBytes, long uploads, int nodes, int drawn, int culled, int draws, int[] perLevel) {
    }

    private final MasonTerrain terrain;
    private final Arena arena = Arena.ofConfined();
    private final MemorySegment matrix = arena.allocate(F32, 16);
    private final MemorySegment stats = arena.allocate(112, 8);
    private MemorySegment ptr;

    TerrainNodes(MasonTerrain terrain, float fadePerSecond, float holdSeconds) {
        this.terrain = terrain;
        try {
            ptr = made((MemorySegment) CREATE.invokeExact(terrain.pointer(), fadePerSecond, holdSeconds));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** Shows a node or replaces its mesh, which may be released right after. {@code snap}: solid at once. */
    public void show(LodMesh mesh, boolean snap) {
        terrain.requireGl();
        try {
            check((int) SHOW.invokeExact(live(), mesh.pointer(), snap ? 1 : 0));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    public void hide(int level, long x, long y, long z) {
        try {
            check((int) HIDE.invokeExact(live(), level, x, y, z));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    public void clear() {
        try {
            check((int) CLEAR.invokeExact(live()));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
        terrain.track();
    }

    /** Moves the fades on by {@code seconds} and picks the nodes in the frustum. Returns how many. */
    public int view(Matrix4fc viewProjection, float seconds, boolean nearestFirst) {
        put(matrix, 0, viewProjection);
        int seen;
        try {
            seen = check((int) VIEW.invokeExact(live(), matrix, terrain.origin(), seconds, nearestFirst ? 1 : 0));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
        terrain.track();
        return seen;
    }

    /** The view's nodes that are not fading. Sets no uniform. */
    public void drawSolid(Layer layer) {
        try {
            check((int) DRAW_SOLID.invokeExact(live(), layer.ordinal()));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** The view's fading nodes, their opacity in uniform {@code fadeLocation} of the bound program (1 afterwards). */
    public void drawFading(Layer layer, int fadeLocation) {
        try {
            check((int) DRAW_FADING.invokeExact(live(), layer.ordinal(), fadeLocation));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    public Stats stats() {
        try {
            check((int) STATS.invokeExact(live(), stats));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
        return new Stats(stats.get(I64, 0), stats.get(I64, 8), stats.get(I64, 16), stats.get(I32, 24), stats.get(I32, 28),
            stats.get(I32, 32), stats.get(I32, 36), stats.asSlice(40, LEVELS * 4L).toArray(I32));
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
        if (ptr == null) throw new IllegalStateException("the terrain nodes are closed");
        return ptr;
    }
}
