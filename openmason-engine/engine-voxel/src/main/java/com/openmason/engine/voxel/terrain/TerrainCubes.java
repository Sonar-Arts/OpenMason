package com.openmason.engine.voxel.terrain;

import com.openmason.engine.rendering.lighting.MasonLights;
import com.openmason.engine.voxel.abi.TerrainAbi;
import com.openmason.engine.voxel.abi.TerrainAbi.mtr_cubes_desc;
import com.openmason.engine.voxel.abi.TerrainAbi.mtr_cubes_stats;
import com.openmason.engine.voxel.abi.TerrainAbi.mtr_view;
import com.openmason.engine.voxel.abi.TerrainAbi.mtr_visible;
import com.openmason.engine.voxel.world.CubeWorld;
import com.openmason.engine.voxel.world.StreamMesh;
import org.joml.Matrix4fc;
import org.joml.Vector3fc;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;

import static com.openmason.engine.voxel.terrain.MasonTerrain.*;

/**
 * The near world's terrain ({@code mtr_cubes}): takes the streamer's cube meshes, finds what the camera sees and draws
 * it. A frame:
 * <ol>
 *   <li>{@link #beginFrame};</li>
 *   <li>shadows, if any: {@link ShadowPass}, which draws the terrain into them (or, with a shader of the host's own,
 *       {@link #drawLight} and {@link #planShadows} + {@link #drawShadow});</li>
 *   <li>{@link #view}, then {@link #drawCamera}, {@link #drawProxies}, {@link #drawWater}, {@link #drawTranslucent}.</li>
 * </ol>
 * With GL 4.3 the GPU culls and, in the camera pass, skips what this frame's depth hides; otherwise the same frustum
 * test runs on the CPU. The host binds shaders and state ({@link MasonTerrain}). GL thread only.
 */
public final class TerrainCubes implements AutoCloseable {

    private static final int GPU_CULL = TerrainAbi.MTR_GPU_CULL, OCCLUSION = TerrainAbi.MTR_OCCLUSION,
        WALK = TerrainAbi.MTR_WALK;

    /** What a mesh holds, in the native order ({@code MTR_LAYER_*}). */
    public enum Layer {
        /** Opaque and cut-out cube faces. */
        SOLID,
        WATER,
        /** Blocks that are not cubes. Drawn with the solid layer. */
        STAMP,
        /** Ice and glass. */
        TRANSLUCENT
    }

    /**
     * @param minCubeY  the world's vertical bounds in cubes, {@code [minCubeY, maxCubeY)}
     * @param meshReach blocks a mesh may stick out of its region (oversize models)
     * @param waterReach room above and below water for the shader's waves
     * @param gpuCull   cull on the GPU where GL 4.3 is there
     * @param occlusion .. and skip hidden meshes in the camera pass
     * @param walk      walk the visibility graph; off, every cube in the frustum counts as visible
     * @param maxProxies most stand-in boxes a frame
     */
    public record Settings(long minCubeY, long maxCubeY, float meshReach, float waterReach, boolean gpuCull,
                           boolean occlusion, boolean walk, int maxProxies) {
    }

    /**
     * What the cubes hold and what the last closed frame drew. {@code layerMeshes} counts draw commands;
     * {@code gpuCull} is 1 in use, 0 not, -1 refused by the driver; {@code gpuFrame} and what follows are the GPU's own
     * counters, a few frames old (-1 = none yet).
     */
    public record Stats(long uploads, long drops, long failures, long[] layerBytes, int[] layerRegions, int[] layerMeshes,
                        int cubes, int gpuCull, int draws, int commands, int gpuDraws, int gpuCommands, int regionsSkipped,
                        int hidden, boolean occlusion, boolean occlusionSkipped, int earlyCommands, int lateCommands,
                        long gpuFrame, int earlyDrawn, int tested, int occluded, int lateDrawn) {
        public static final Stats NONE = new Stats(0, 0, 0, new long[4], new int[4], new int[4], 0, 0, 0, 0, 0, 0, 0, 0,
            false, false, 0, 0, -1, 0, 0, 0, 0);

        public long bytes(Layer layer) {
            return layerBytes[layer.ordinal()];
        }

        public int regions(Layer layer) {
            return layerRegions[layer.ordinal()];
        }

        public int meshes(Layer layer) {
            return layerMeshes[layer.ordinal()];
        }
    }

    /** What the last {@link TerrainCubes#view} found. */
    public final class Visible {
        private Visible() {
        }

        /** False: no walk ran, the frustum alone decided. */
        public boolean walked() {
            return mtr_visible.get_walked(visible) != 0;
        }

        /** Visible cubes with a mesh that may draw. */
        public int cubes() {
            return mtr_visible.get_cubes(visible);
        }

        /** Visible cubes that are not loaded. */
        public long missingTotal() {
            return mtr_visible.get_missing_total(visible);
        }

        /** .. of which stand-ins may cover. */
        public int missing() {
            return mtr_visible.get_missing(visible);
        }

        public int translucent() {
            return mtr_visible.get_translucent(visible);
        }

        public int water() {
            return mtr_visible.get_water(visible);
        }

        /** In cubes. */
        public int walkRadius() {
            return mtr_visible.get_walk_radius(visible);
        }

        public long walkNanos() {
            return mtr_visible.get_walk_nanos(visible);
        }
    }

    private final MasonTerrain terrain;
    private final Arena arena = Arena.ofConfined();
    private final MemorySegment view = arena.allocate(120, 8);
    private final MemorySegment visible = arena.allocate(40, 8);
    private final MemorySegment matrix = arena.allocate(F32, 16);
    private final MemorySegment color = arena.allocate(F32, 3);
    private final MemorySegment stats = arena.allocate(168, 8);
    private final MemorySegment positions = arena.allocate(F32, MasonLights.MAX_NEAR * 3L);
    private final Visible found = new Visible();
    private MemorySegment ptr;

    TerrainCubes(MasonTerrain terrain, Settings s) {
        this.terrain = terrain;
        try (Arena scratch = Arena.ofConfined()) {
            MemorySegment desc = scratch.allocate(32, 8);
            mtr_cubes_desc.set_min_cube_y(desc, s.minCubeY);
            mtr_cubes_desc.set_max_cube_y(desc, s.maxCubeY);
            mtr_cubes_desc.set_mesh_reach(desc, s.meshReach);
            mtr_cubes_desc.set_water_reach(desc, s.waterReach);
            mtr_cubes_desc.set_flags(desc, (s.gpuCull ? GPU_CULL : 0) | (s.occlusion ? OCCLUSION : 0) | (s.walk ? WALK : 0));
            mtr_cubes_desc.set_max_proxies(desc, s.maxProxies);
            ptr = made(TerrainAbi.mtr_cubes_create(terrain.pointer(), desc));
        }
    }

    // ---- meshes ----

    /**
     * Uploads a cube's mesh in place of its last one; the native memory may be released right after.
     *
     * @param ready the cube's column is ready already ({@link #setReady})
     * @return whether the cube has a mesh now: false for an empty one
     * @throws IllegalStateException when the upload failed; the cube then has no mesh and should be asked for again
     */
    public boolean accept(StreamMesh mesh, boolean ready) {
        terrain.requireGl();
        return check(TerrainAbi.mtr_cubes_accept(live(), mesh.pointer(), ready ? 1 : 0)) == 1;
    }

    public void drop(long cx, long cy, long cz) {
        check(TerrainAbi.mtr_cubes_drop(live(), cx, cy, cz));
    }

    /** Drops every mesh and every column's readiness (another world). */
    public void clear() {
        check(TerrainAbi.mtr_cubes_clear(live()));
        terrain.track();
    }

    /** Whether all cubes of a column are there, so that it can take over from far terrain. */
    public void setReady(long cx, long cz, boolean ready) {
        check(TerrainAbi.mtr_cubes_set_ready(live(), cx, cz, ready ? 1 : 0));
    }

    public boolean isReady(long cx, long cz) {
        return TerrainAbi.mtr_cubes_ready(live(), cx, cz) != 0;
    }

    /** While on, cubes of columns that are not ready stay hidden: far terrain draws there. */
    public void setHandover(boolean on) {
        check(TerrainAbi.mtr_cubes_set_handover(live(), on ? 1 : 0));
    }

    // ---- a frame ----

    /** Closes the last frame's counters and trims memory. Before the frame's first draw. */
    public void beginFrame() {
        check(TerrainAbi.mtr_cubes_begin_frame(live()));
        terrain.track();
    }

    /**
     * Finds what the camera sees, for the draws below.
     *
     * @param world          the voxels to walk, or null for the frustum alone
     * @param viewProjection of positions relative to {@link com.openmason.engine.rendering.RenderOrigin}
     * @param radius         render distance in blocks
     */
    public Visible view(CubeWorld world, Matrix4fc viewProjection, double cameraX, double cameraY, double cameraZ, int radius) {
        put(view, 0, viewProjection);
        MemorySegment.copy(terrain.origin(), 0, view, 64, 24);
        mtr_view.set_camera(view, 0, cameraX);
        mtr_view.set_camera(view, 1, cameraY);
        mtr_view.set_camera(view, 2, cameraZ);
        mtr_view.set_radius(view, radius);
        MemorySegment voxels = world == null ? MemorySegment.NULL : world.pointer();
        check(TerrainAbi.mtr_cubes_view(live(), voxels, view, visible));
        return found;
    }

    public Visible visible() {
        return found;
    }

    /** Solid terrain of the view. Nothing nearer than the sky may be in the depth buffer yet. */
    public void drawCamera() {
        drawCamera(0);
    }

    /**
     * {@link #drawCamera()}, laying the depth down first with {@code depthProgram} (0 = not), so that the current
     * program shades only what shows. The depth program must place vertices as the current one does (an invariant
     * {@code gl_Position}) and discard the same fragments; it stays the caller's.
     */
    public void drawCamera(int depthProgram) {
        check(TerrainAbi.mtr_cubes_draw_camera(live(), depthProgram));
    }

    /** The view's water, farthest cubes first. */
    public void drawWater() {
        draw(Layer.WATER);
    }

    /** The view's ice and glass, farthest cubes first. */
    public void drawTranslucent() {
        draw(Layer.TRANSLUCENT);
    }

    private void draw(Layer layer) {
        check(TerrainAbi.mtr_cubes_draw_layer(live(), layer.ordinal()));
    }

    /**
     * Boxes of one colour where the view meets cubes that are not loaded. Own shader: leaves program 0, no culling, no
     * polygon offset. Returns how many.
     */
    public int drawProxies(Vector3fc rgb) {
        color.setAtIndex(F32, 0, rgb.x());
        color.setAtIndex(F32, 1, rgb.y());
        color.setAtIndex(F32, 2, rgb.z());
        return check(TerrainAbi.mtr_cubes_draw_proxies(live(), color));
    }

    /** Solid terrain in a light's frustum, whatever the camera sees. */
    public void drawLight(Matrix4fc viewProjection) {
        put(matrix, 0, viewProjection);
        check(TerrainAbi.mtr_cubes_draw_light(live(), matrix, terrain.origin()));
    }

    /**
     * {@link MasonLights.PointShadows#plan} over the cubes that may draw, for {@code count} lights at their render
     * positions (xyz a light).
     */
    public void planShadows(MasonLights.PointShadows shadows, float[] renderPositions, int count) {
        if (count < 0 || count > MasonLights.MAX_NEAR || renderPositions.length < count * 3) {
            throw new IllegalArgumentException(count + " lights need " + count * 3 + " floats (max " + MasonLights.MAX_NEAR
                + " lights)");
        }
        MemorySegment.copy(renderPositions, 0, positions, F32, 0, count * 3);
        check(TerrainAbi.mtr_cubes_plan_shadows(live(), shadows.pointer(), terrain.origin(), positions, count,
            MemorySegment.NULL, 0));
    }

    /** Draws the terrain a planned face sees. */
    public void drawShadow(MasonLights.PointShadows shadows, int light, int face) {
        check(TerrainAbi.mtr_cubes_draw_shadow(live(), shadows.pointer(), light, face));
    }

    public Stats stats() {
        check(TerrainAbi.mtr_cubes_stats_of(live(), stats));
        return new Stats(mtr_cubes_stats.get_uploads(stats), mtr_cubes_stats.get_drops(stats), mtr_cubes_stats.get_failures(stats), stats.asSlice(24, 32).toArray(I64),
            stats.asSlice(56, 16).toArray(I32), stats.asSlice(72, 16).toArray(I32), mtr_cubes_stats.get_cubes(stats), mtr_cubes_stats.get_gpu_cull(stats),
            mtr_cubes_stats.get_draws(stats), mtr_cubes_stats.get_commands(stats), mtr_cubes_stats.get_gpu_draws(stats), mtr_cubes_stats.get_gpu_commands(stats), mtr_cubes_stats.get_regions_skipped(stats),
            mtr_cubes_stats.get_hidden(stats), mtr_cubes_stats.get_occlusion(stats) != 0, mtr_cubes_stats.get_occlusion_skipped(stats) != 0, mtr_cubes_stats.get_early_commands(stats), mtr_cubes_stats.get_late_commands(stats),
            mtr_cubes_stats.get_gpu_frame(stats), mtr_cubes_stats.get_early_drawn(stats), mtr_cubes_stats.get_tested(stats), mtr_cubes_stats.get_occluded(stats), mtr_cubes_stats.get_late_drawn(stats));
    }

    /** Why the last thing that failed did: the GPU culler, the walk. */
    public String lastError() {
        return MasonTerrain.lastError();
    }

    @Override
    public void close() {
        if (ptr == null) return;
        try {
            TerrainAbi.mtr_cubes_destroy(ptr);
        } finally {
            ptr = null;
            arena.close();
            terrain.track();
        }
    }

    /** For the shadow pass. */
    MemorySegment pointer() {
        return live();
    }

    private MemorySegment live() {
        if (ptr == null) throw new IllegalStateException("the terrain cubes are closed");
        return ptr;
    }
}
