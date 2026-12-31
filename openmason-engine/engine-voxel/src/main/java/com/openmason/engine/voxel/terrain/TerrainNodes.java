package com.openmason.engine.voxel.terrain;

import com.openmason.engine.voxel.abi.TerrainAbi;
import com.openmason.engine.voxel.abi.TerrainAbi.mtr_nodes_stats;
import com.openmason.engine.voxel.world.LodMesh;
import org.joml.Matrix4fc;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;

import static com.openmason.engine.voxel.terrain.MasonTerrain.*;

/**
 * The octree LOD's node meshes ({@code mtr_nodes}): shown nodes fade in, hidden ones stay until what replaces them is
 * there, and the solid ones draw in one call. Once a frame {@link #view}, then for terrain and water
 * {@link #drawSolid} (as often as wanted: a depth pass) and {@link #drawFading}. GL thread only.
 */
public final class TerrainNodes implements AutoCloseable {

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
        ptr = made(TerrainAbi.mtr_nodes_create(terrain.pointer(), fadePerSecond, holdSeconds));
    }

    /** Shows a node or replaces its mesh, which may be released right after. {@code snap}: solid at once. */
    public void show(LodMesh mesh, boolean snap) {
        terrain.requireGl();
        check(TerrainAbi.mtr_nodes_show(live(), mesh.pointer(), snap ? 1 : 0));
    }

    public void hide(int level, long x, long y, long z) {
        check(TerrainAbi.mtr_nodes_hide(live(), level, x, y, z));
    }

    public void clear() {
        check(TerrainAbi.mtr_nodes_clear(live()));
        terrain.track();
    }

    /** Moves the fades on by {@code seconds} and picks the nodes in the frustum. Returns how many. */
    public int view(Matrix4fc viewProjection, float seconds, boolean nearestFirst) {
        put(matrix, 0, viewProjection);
        int seen = check(TerrainAbi.mtr_nodes_view(live(), matrix, terrain.origin(), seconds, nearestFirst ? 1 : 0));
        terrain.track();
        return seen;
    }

    /** The view's nodes that are not fading. Sets no uniform. */
    public void drawSolid(Layer layer) {
        check(TerrainAbi.mtr_nodes_draw_solid(live(), layer.ordinal()));
    }

    /** The view's fading nodes, their opacity in uniform {@code fadeLocation} of the bound program (1 afterwards). */
    public void drawFading(Layer layer, int fadeLocation) {
        check(TerrainAbi.mtr_nodes_draw_fading(live(), layer.ordinal(), fadeLocation));
    }

    public Stats stats() {
        check(TerrainAbi.mtr_nodes_stats_of(live(), stats));
        return new Stats(mtr_nodes_stats.get_bytes(stats), mtr_nodes_stats.get_used_bytes(stats), mtr_nodes_stats.get_uploads(stats), mtr_nodes_stats.get_nodes(stats), mtr_nodes_stats.get_drawn(stats),
            mtr_nodes_stats.get_culled(stats), mtr_nodes_stats.get_draws(stats), stats.asSlice(40, LEVELS * 4L).toArray(I32));
    }

    @Override
    public void close() {
        if (ptr == null) return;
        try {
            TerrainAbi.mtr_nodes_destroy(ptr);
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
