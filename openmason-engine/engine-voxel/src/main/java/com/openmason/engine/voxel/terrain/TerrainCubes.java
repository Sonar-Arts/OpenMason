package com.openmason.engine.voxel.terrain;

import com.openmason.engine.cenda.NativeApi;
import com.openmason.engine.rendering.lighting.MasonLights;
import com.openmason.engine.voxel.world.CubeWorld;
import com.openmason.engine.voxel.world.StreamMesh;
import org.joml.Matrix4fc;
import org.joml.Vector3fc;

import java.lang.foreign.Arena;
import java.lang.foreign.FunctionDescriptor;
import java.lang.foreign.MemorySegment;
import java.lang.invoke.MethodHandle;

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

    private static final MethodHandle CREATE = API.function("mtr_cubes_create", FunctionDescriptor.of(ADDR, ADDR, ADDR));
    private static final MethodHandle DESTROY = API.function("mtr_cubes_destroy", FunctionDescriptor.ofVoid(ADDR));
    private static final MethodHandle ACCEPT = API.function("mtr_cubes_accept", FunctionDescriptor.of(I32, ADDR, ADDR, I32));
    private static final MethodHandle DROP = API.function("mtr_cubes_drop", FunctionDescriptor.of(I32, ADDR, I64, I64, I64));
    private static final MethodHandle CLEAR = API.function("mtr_cubes_clear", FunctionDescriptor.of(I32, ADDR));
    private static final MethodHandle SET_READY = API.function("mtr_cubes_set_ready",
        FunctionDescriptor.of(I32, ADDR, I64, I64, I32));
    private static final MethodHandle READY = API.function("mtr_cubes_ready", FunctionDescriptor.of(I32, ADDR, I64, I64));
    private static final MethodHandle SET_HANDOVER = API.function("mtr_cubes_set_handover", FunctionDescriptor.of(I32, ADDR, I32));
    private static final MethodHandle BEGIN_FRAME = API.function("mtr_cubes_begin_frame", FunctionDescriptor.of(I32, ADDR));
    private static final MethodHandle VIEW = API.function("mtr_cubes_view", FunctionDescriptor.of(I32, ADDR, ADDR, ADDR, ADDR));
    private static final MethodHandle DRAW_CAMERA = API.function("mtr_cubes_draw_camera", FunctionDescriptor.of(I32, ADDR, I32));
    private static final MethodHandle DRAW_LAYER = API.function("mtr_cubes_draw_layer", FunctionDescriptor.of(I32, ADDR, I32));
    private static final MethodHandle DRAW_LIGHT = API.function("mtr_cubes_draw_light", FunctionDescriptor.of(I32, ADDR, ADDR, ADDR));
    private static final MethodHandle PLAN_SHADOWS = API.function("mtr_cubes_plan_shadows",
        FunctionDescriptor.of(I32, ADDR, ADDR, ADDR, ADDR, I32, ADDR, I32));
    private static final MethodHandle DRAW_SHADOW = API.function("mtr_cubes_draw_shadow",
        FunctionDescriptor.of(I32, ADDR, ADDR, I32, I32));
    private static final MethodHandle DRAW_PROXIES = API.function("mtr_cubes_draw_proxies", FunctionDescriptor.of(I32, ADDR, ADDR));
    private static final MethodHandle STATS = API.function("mtr_cubes_stats_of", FunctionDescriptor.of(I32, ADDR, ADDR));

    private static final int GPU_CULL = 1, OCCLUSION = 2, WALK = 4;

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
            return visible.get(I32, 16) != 0;
        }

        /** Visible cubes with a mesh that may draw. */
        public int cubes() {
            return visible.get(I32, 20);
        }

        /** Visible cubes that are not loaded. */
        public long missingTotal() {
            return visible.get(I64, 0);
        }

        /** .. of which stand-ins may cover. */
        public int missing() {
            return visible.get(I32, 24);
        }

        public int translucent() {
            return visible.get(I32, 28);
        }

        public int water() {
            return visible.get(I32, 32);
        }

        /** In cubes. */
        public int walkRadius() {
            return visible.get(I32, 36);
        }

        public long walkNanos() {
            return visible.get(I64, 8);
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
            desc.set(I64, 0, s.minCubeY);
            desc.set(I64, 8, s.maxCubeY);
            desc.set(F32, 16, s.meshReach);
            desc.set(F32, 20, s.waterReach);
            desc.set(I32, 24, (s.gpuCull ? GPU_CULL : 0) | (s.occlusion ? OCCLUSION : 0) | (s.walk ? WALK : 0));
            desc.set(I32, 28, s.maxProxies);
            ptr = made((MemorySegment) CREATE.invokeExact(terrain.pointer(), desc));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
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
        try {
            return check((int) ACCEPT.invokeExact(live(), mesh.pointer(), ready ? 1 : 0)) == 1;
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    public void drop(long cx, long cy, long cz) {
        try {
            check((int) DROP.invokeExact(live(), cx, cy, cz));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** Drops every mesh and every column's readiness (another world). */
    public void clear() {
        try {
            check((int) CLEAR.invokeExact(live()));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
        terrain.track();
    }

    /** Whether all cubes of a column are there, so that it can take over from far terrain. */
    public void setReady(long cx, long cz, boolean ready) {
        try {
            check((int) SET_READY.invokeExact(live(), cx, cz, ready ? 1 : 0));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    public boolean isReady(long cx, long cz) {
        try {
            return (int) READY.invokeExact(live(), cx, cz) != 0;
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** While on, cubes of columns that are not ready stay hidden: far terrain draws there. */
    public void setHandover(boolean on) {
        try {
            check((int) SET_HANDOVER.invokeExact(live(), on ? 1 : 0));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    // ---- a frame ----

    /** Closes the last frame's counters and trims memory. Before the frame's first draw. */
    public void beginFrame() {
        try {
            check((int) BEGIN_FRAME.invokeExact(live()));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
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
        view.set(F64, 88, cameraX);
        view.set(F64, 96, cameraY);
        view.set(F64, 104, cameraZ);
        view.set(I32, 112, radius);
        MemorySegment voxels = world == null ? MemorySegment.NULL : world.pointer();
        try {
            check((int) VIEW.invokeExact(live(), voxels, view, visible));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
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
        try {
            check((int) DRAW_CAMERA.invokeExact(live(), depthProgram));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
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
        try {
            check((int) DRAW_LAYER.invokeExact(live(), layer.ordinal()));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /**
     * Boxes of one colour where the view meets cubes that are not loaded. Own shader: leaves program 0, no culling, no
     * polygon offset. Returns how many.
     */
    public int drawProxies(Vector3fc rgb) {
        color.setAtIndex(F32, 0, rgb.x());
        color.setAtIndex(F32, 1, rgb.y());
        color.setAtIndex(F32, 2, rgb.z());
        try {
            return check((int) DRAW_PROXIES.invokeExact(live(), color));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** Solid terrain in a light's frustum, whatever the camera sees. */
    public void drawLight(Matrix4fc viewProjection) {
        put(matrix, 0, viewProjection);
        try {
            check((int) DRAW_LIGHT.invokeExact(live(), matrix, terrain.origin()));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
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
        try {
            check((int) PLAN_SHADOWS.invokeExact(live(), shadows.pointer(), terrain.origin(), positions, count,
                MemorySegment.NULL, 0));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** Draws the terrain a planned face sees. */
    public void drawShadow(MasonLights.PointShadows shadows, int light, int face) {
        try {
            check((int) DRAW_SHADOW.invokeExact(live(), shadows.pointer(), light, face));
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
        return new Stats(stats.get(I64, 0), stats.get(I64, 8), stats.get(I64, 16), stats.asSlice(24, 32).toArray(I64),
            stats.asSlice(56, 16).toArray(I32), stats.asSlice(72, 16).toArray(I32), stats.get(I32, 88), stats.get(I32, 92),
            stats.get(I32, 96), stats.get(I32, 100), stats.get(I32, 104), stats.get(I32, 108), stats.get(I32, 112),
            stats.get(I32, 116), stats.get(I32, 120) != 0, stats.get(I32, 124) != 0, stats.get(I32, 128), stats.get(I32, 132),
            stats.get(I64, 144), stats.get(I32, 152), stats.get(I32, 156), stats.get(I32, 160), stats.get(I32, 164));
    }

    /** Why the last thing that failed did: the GPU culler, the walk. */
    public String lastError() {
        return MasonTerrain.lastError();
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

    /** For the shadow pass. */
    MemorySegment pointer() {
        return live();
    }

    private MemorySegment live() {
        if (ptr == null) throw new IllegalStateException("the terrain cubes are closed");
        return ptr;
    }
}
