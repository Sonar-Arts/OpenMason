package com.openmason.engine.voxel.terrain;

import com.openmason.engine.cenda.NativeApi;
import com.openmason.engine.diagnostics.GpuMemoryTracker;
import com.openmason.engine.rendering.CendaRender;
import com.openmason.engine.rendering.RenderOrigin;
import com.openmason.engine.rendering.lighting.MasonLights;
import com.openmason.engine.rendering.model.draw.JointPaletteTexture;
import com.openmason.engine.rendering.model.draw.ModelGpuMesh;
import com.openmason.engine.rendering.shadow.ShadowCascade;
import com.openmason.engine.rig.JointPalette;
import com.openmason.engine.voxel.mms.mmsCore.MmsQuadCodec;
import org.joml.Matrix4fc;

import java.lang.foreign.Arena;
import java.lang.foreign.FunctionDescriptor;
import java.lang.foreign.MemorySegment;
import java.lang.invoke.MethodHandle;

import static com.openmason.engine.voxel.terrain.MasonTerrain.ADDR;
import static com.openmason.engine.voxel.terrain.MasonTerrain.F32;
import static com.openmason.engine.voxel.terrain.MasonTerrain.F64;
import static com.openmason.engine.voxel.terrain.MasonTerrain.I32;
import static com.openmason.engine.voxel.terrain.MasonTerrain.I64;

/**
 * The engine's shadow passes ({@code mason/shadow.h}, {@code msd_*}): the sun's cascades and the point lights' faces,
 * terrain and moving casters. The host says what casts and poses it; the pass culls, draws and owns the sun map. A frame:
 * <ol>
 *   <li>{@link #clearCasters}, {@link #addCaster} for everything that may cast;</li>
 *   <li>{@link #planSun}; {@link #wanted} names the casters a view sees: {@link #addModel} for each; {@link #drawSun};</li>
 *   <li>{@link #planPoints}; again {@link #wanted} (each caster is named once a frame) and {@link #addModel};
 *       {@link #drawPoints}.</li>
 * </ol>
 * Both draws put the host's GL state back. Render space is relative to {@link RenderOrigin}. GL thread only.
 */
public final class ShadowPass implements AutoCloseable {

    /** Must equal {@code MSD_ABI_VERSION} in shadow.h (build-kernels.sh greps this spelling). */
    static final int EXPECTED_ABI = 1;

    private static final NativeApi API = NativeApi.open("Mason shadow passes", "msd_abi_version", EXPECTED_ABI);
    private static final MethodHandle LAST_ERROR = API.function("msd_last_error", FunctionDescriptor.of(ADDR));
    private static final MethodHandle CREATE = API.function("msd_create", FunctionDescriptor.of(ADDR, ADDR));
    private static final MethodHandle DESTROY = API.function("msd_destroy", FunctionDescriptor.ofVoid(ADDR));
    private static final MethodHandle CLEAR = API.function("msd_casters_clear", FunctionDescriptor.of(I32, ADDR));
    private static final MethodHandle ADD = API.function("msd_casters_add", FunctionDescriptor.of(I32, ADDR, ADDR, I32));
    private static final MethodHandle WANTED = API.function("msd_casters_wanted", FunctionDescriptor.of(I32, ADDR, ADDR, I32));
    private static final MethodHandle MODEL = API.function("msd_casters_model", FunctionDescriptor.of(I32, ADDR, I32, ADDR));
    private static final MethodHandle SUN_SET = API.function("msd_sun_set", FunctionDescriptor.of(I32, ADDR, ADDR));
    private static final MethodHandle SUN_PLAN = API.function("msd_sun_plan", FunctionDescriptor.of(I32, ADDR, ADDR, ADDR, I32));
    private static final MethodHandle SUN_DRAW = API.function("msd_sun_draw", FunctionDescriptor.of(I32, ADDR, ADDR, I32));
    private static final MethodHandle SUN_BIND = API.function("msd_sun_bind", FunctionDescriptor.of(I32, ADDR, I32));
    private static final MethodHandle POINT_PLAN = API.function("msd_point_plan",
        FunctionDescriptor.of(I32, ADDR, ADDR, ADDR, ADDR, ADDR, I32, ADDR, I32));
    private static final MethodHandle POINT_DRAW = API.function("msd_point_draw",
        FunctionDescriptor.of(I32, ADDR, ADDR, ADDR, I32, I32));
    private static final MethodHandle STATS = API.function("msd_stats_of", FunctionDescriptor.of(I32, ADDR, ADDR));

    /** Casts into the sun's cascades. */
    public static final int SUN = 1;
    /** Casts into the point lights' faces. */
    public static final int POINT = 2;

    private static final int VIEW_BYTES = 88;

    /**
     * What the last draws did, {@code [0]} the sun's and {@code [1]} the point lights'.
     *
     * @param uploadedBytes poses and lists sent since the pass was made
     * @param casters       added since {@link #clearCasters}, with {@code models} given for them
     * @param views         views with casters in them
     * @param instances     models drawn over all views, in {@code draws} draw calls
     * @param terrain       layers whose terrain was drawn
     */
    public record Stats(long uploadedBytes, int casters, int models, int[] views, int[] instances, int[] draws, int[] terrain) {
    }

    private final Arena arena = Arena.ofConfined();
    private final MemorySegment origin = arena.allocate(I64, 3);
    private final MemorySegment caster = arena.allocate(40, 8);
    private final MemorySegment model = arena.allocate(56, 8);
    private final MemorySegment base = arena.allocate(F32, 16);
    private final MemorySegment views = arena.allocate((long) VIEW_BYTES * MasonLights.MAX_CASCADES, 8);
    private final MemorySegment sun = arena.allocate(16, 4);
    private final MemorySegment positions = arena.allocate(F32, MasonLights.MAX_NEAR * 3L);
    private final MemorySegment wanted = arena.allocate(I32, 64);
    /** Holds what comes from Java arrays, for the length of a call. */
    private Arena scratchArena = Arena.ofConfined();
    private MemorySegment scratch = scratchArena.allocate(4096, 8);
    private MemorySegment ptr;
    private int wantedCount, wantedNext;
    private boolean glReady;
    private long trackedBytes, mapBytes;

    /** @param blockUnit texture unit the block texture array is drawn from */
    public static ShadowPass create(int blockUnit) {
        API.require();
        return new ShadowPass(blockUnit);
    }

    private ShadowPass(int blockUnit) {
        try (Arena once = Arena.ofConfined()) {
            MemorySegment desc = once.allocate(16, 4);
            desc.set(I32, 0, blockUnit);
            desc.set(I32, 4, MmsQuadCodec.QUAD_TEXTURE_UNIT);
            desc.set(I32, 8, JointPaletteTexture.DEFAULT_UNIT);  // the units model draws use, and unbind
            ptr = (MemorySegment) CREATE.invokeExact(desc);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
        if (ptr.equals(MemorySegment.NULL)) throw new IllegalStateException(lastError());
    }

    // ---- casters ----

    /** Starts a frame: forgets the casters and both plans. */
    public void clearCasters() {
        wantedCount = wantedNext = 0;
        try {
            check((int) CLEAR.invokeExact(live()));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /**
     * Adds a caster: a sphere around it in any pose, at a world position.
     *
     * @param sunMargin it casts into a cascade while, horizontally, within the cascade's radius + this of its centre;
     *                  negative: wherever the cascade's volume holds it
     * @param passes    {@link #SUN} | {@link #POINT}
     * @return its index
     */
    public int addCaster(double x, double y, double z, float radius, float sunMargin, int passes) {
        caster.set(F64, 0, x);
        caster.set(F64, 8, y);
        caster.set(F64, 16, z);
        caster.set(F32, 24, radius);
        caster.set(F32, 28, sunMargin);
        caster.set(I32, 32, passes);
        try {
            return check((int) ADD.invokeExact(live(), caster, 1));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** The next caster a planned view sees, or -1. Each is named once a frame: give it its models now. */
    public int wanted() {
        if (wantedNext == wantedCount) {
            try {
                wantedCount = check((int) WANTED.invokeExact(live(), wanted, 64));
            } catch (Throwable t) {
                throw NativeApi.rethrow(t);
            }
            wantedNext = 0;
            if (wantedCount == 0) return -1;
        }
        return wanted.getAtIndex(I32, wantedNext++);
    }

    /**
     * One posed model of {@code caster}; a caster may have several, or none.
     *
     * @param ranges       what to draw of the mesh: first index and index count, a pair each
     * @param pose         the joints' skin matrices
     * @param base         model to render space, or null when the joints are in render space already
     * @param morphWeights the shape keys' weights, or null for their defaults
     */
    public void addModel(int caster, ModelGpuMesh mesh, int[] ranges, JointPalette pose, Matrix4fc base, float[] morphWeights) {
        addModel(caster, mesh, ranges, pose.nativeSkin(), pose.count(), base, morphWeights, 0);
    }

    /** {@link #addModel(int, ModelGpuMesh, int[], JointPalette, Matrix4fc, float[])} for a pose kept as an array. */
    public void addModel(int caster, ModelGpuMesh mesh, int[] ranges, float[] joints, Matrix4fc base, float[] morphWeights) {
        long at = room(joints.length * 4L, 0);
        MemorySegment.copy(joints, 0, scratch, F32, at, joints.length);
        addModel(caster, mesh, ranges, scratch.asSlice(at), joints.length / 16, base, morphWeights, joints.length * 4L);
    }

    private void addModel(int caster, ModelGpuMesh mesh, int[] ranges, MemorySegment joints, int jointCount, Matrix4fc base,
                          float[] morphWeights, long used) {
        float[] weights = mesh.clampedMorphWeights(morphWeights);
        long morphBytes = weights == null ? 0 : weights.length * 4L;
        MemorySegment before = scratch;
        long at = room(ranges.length * 4L + morphBytes, used);
        if (used > 0 && scratch != before) joints = scratch;  // moved to a larger one, the joints first
        MemorySegment.copy(ranges, 0, scratch, I32, at, ranges.length);
        long weightsAt = at + ranges.length * 4L;
        if (weights != null) MemorySegment.copy(weights, 0, scratch, F32, weightsAt, weights.length);
        if (base != null) MasonTerrain.put(this.base, 0, base);
        model.set(I32, 0, mesh.vao());
        model.set(I32, 4, mesh.skinInfluenceTexture());
        model.set(I32, 8, mesh.morphRecordTexture());
        model.set(I32, 12, jointCount);
        model.set(I32, 16, weights == null ? 0 : weights.length);
        model.set(I32, 20, ranges.length / 2);
        model.set(ADDR, 24, scratch.asSlice(at));
        model.set(ADDR, 32, joints);
        model.set(ADDR, 40, base == null ? MemorySegment.NULL : this.base);
        model.set(ADDR, 48, weights == null ? MemorySegment.NULL : scratch.asSlice(weightsAt));
        try {
            check((int) MODEL.invokeExact(live(), caster, model));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** Room for {@code bytes} after the first {@code used} ones, which are kept. Returns {@code used}. */
    private long room(long bytes, long used) {
        if (used + bytes > scratch.byteSize()) {
            Arena larger = Arena.ofConfined();
            MemorySegment grown = larger.allocate(Math.max(used + bytes, scratch.byteSize() * 2), 8);
            MemorySegment.copy(scratch, 0, grown, 0, used);
            scratchArena.close();
            scratchArena = larger;
            scratch = grown;
        }
        return used;
    }

    // ---- the sun ----

    /**
     * The sun map: {@code layers} depth layers and the polygon offset casters are pushed away from the light by. A new size
     * loses what every layer holds: plan them all in the same frame.
     */
    public void setSun(int resolution, int layers, float offsetFactor, float offsetUnits) {
        sun.set(I32, 0, resolution);
        sun.set(I32, 4, layers);
        sun.set(F32, 8, offsetFactor);
        sun.set(F32, 12, offsetUnits);
        try {
            check((int) SUN_SET.invokeExact(live(), sun));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
        mapBytes = (long) resolution * resolution * 4L * layers;
    }

    /** Plans the cascades of {@code update}, each into the layer of its index; the others keep their depth. */
    public void planSun(ShadowCascade[] cascades, boolean[] update) {
        int count = 0;
        for (int i = 0; i < cascades.length; i++) {
            if (!update[i]) continue;
            ShadowCascade c = cascades[i];
            long at = (long) VIEW_BYTES * count++;
            MasonTerrain.put(views, at, c.lightViewProjRender);
            views.set(F32, at + 64, c.centerRender.x);
            views.set(F32, at + 68, c.centerRender.y);
            views.set(F32, at + 72, c.centerRender.z);
            views.set(F32, at + 76, c.radius);
            views.set(I32, at + 80, i);
            views.set(I32, at + 84, 0);
        }
        try {
            check((int) SUN_PLAN.invokeExact(live(), origin(), views, count));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /**
     * Draws the planned cascades.
     *
     * @param terrain       the near world, or null for none
     * @param blockTextures the block texture array cut-out faces are tested against
     */
    public void drawSun(TerrainCubes terrain, int blockTextures) {
        requireGl();
        try {
            check((int) SUN_DRAW.invokeExact(live(), pointer(terrain), blockTextures));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
        track(mapBytes);
    }

    /** Binds the map for a {@code sampler2DArrayShadow}; nothing before the first {@link #drawSun}. */
    public void bindSun(int unit) {
        requireGl();
        try {
            check((int) SUN_BIND.invokeExact(live(), unit));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    // ---- point lights ----

    /** The casters each light leaves out: whoever carries it, the fire around it. */
    public static final class Exclusions {
        private int[] pairs = new int[16];
        private int count;

        public void clear() {
            count = 0;
        }

        public void add(int light, int caster) {
            if (count * 2 == pairs.length) pairs = java.util.Arrays.copyOf(pairs, pairs.length * 2);
            pairs[count * 2] = light;
            pairs[count++ * 2 + 1] = caster;
        }
    }

    /**
     * Plans {@code shadows} for {@code count} lights at their render positions (xyz a light), over the terrain that may
     * draw and the casters of {@link #POINT}.
     */
    public void planPoints(TerrainCubes terrain, MasonLights.PointShadows shadows, float[] renderPositions, int count,
                           Exclusions exclusions) {
        if (count < 0 || count > MasonLights.MAX_NEAR || renderPositions.length < count * 3) {
            throw new IllegalArgumentException(count + " lights need " + count * 3 + " floats (max " + MasonLights.MAX_NEAR
                + " lights)");
        }
        MemorySegment.copy(renderPositions, 0, positions, F32, 0, count * 3);
        long at = room(exclusions.count * 8L, 0);
        MemorySegment.copy(exclusions.pairs, 0, scratch, I32, at, exclusions.count * 2);
        try {
            check((int) POINT_PLAN.invokeExact(live(), pointer(terrain), shadows.pointer(), origin(), positions, count, scratch,
                exclusions.count));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** Draws what {@link #planPoints} planned, with the same terrain, and binds the live layers on {@code unit}. */
    public void drawPoints(TerrainCubes terrain, MasonLights.PointShadows shadows, int blockTextures, int unit) {
        requireGl();
        try {
            check((int) POINT_DRAW.invokeExact(live(), pointer(terrain), shadows.pointer(), blockTextures, unit));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    public Stats stats() {
        try (Arena once = Arena.ofConfined()) {
            MemorySegment s = once.allocate(48, 8);
            check((int) STATS.invokeExact(live(), s));
            return new Stats(s.get(I64, 0), s.get(I32, 8), s.get(I32, 12), pair(s, 16), pair(s, 24), pair(s, 32), pair(s, 40));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    private static int[] pair(MemorySegment s, long at) {
        return new int[] {s.get(I32, at), s.get(I32, at + 4)};
    }

    /** Frees the map and the programs; the GL context must be current if anything was drawn. */
    @Override
    public void close() {
        if (ptr == null) return;
        try {
            DESTROY.invokeExact(ptr);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        } finally {
            ptr = null;
            track(0);
            arena.close();
            scratchArena.close();
        }
    }

    // ---- the rest ----

    private static MemorySegment pointer(TerrainCubes terrain) {
        return terrain == null ? MemorySegment.NULL : terrain.pointer();
    }

    private MemorySegment origin() {
        origin.setAtIndex(I64, 0, RenderOrigin.blockX());
        origin.setAtIndex(I64, 1, RenderOrigin.blockY());
        origin.setAtIndex(I64, 2, RenderOrigin.blockZ());
        return origin;
    }

    private void requireGl() {
        if (glReady) return;
        CendaRender.requireGl();
        glReady = true;
    }

    private void track(long bytes) {
        GpuMemoryTracker tracker = GpuMemoryTracker.getInstance();
        if (bytes > trackedBytes) tracker.track(GpuMemoryTracker.Category.SHADOW_MAP, bytes - trackedBytes);
        if (bytes < trackedBytes) tracker.untrack(GpuMemoryTracker.Category.SHADOW_MAP, trackedBytes - bytes);
        trackedBytes = bytes;
    }

    private MemorySegment live() {
        if (ptr == null) throw new IllegalStateException("the shadow pass is closed");
        return ptr;
    }

    private static int check(int result) {
        if (result < 0) throw new IllegalStateException(lastError());
        return result;
    }

    private static String lastError() {
        try {
            return NativeApi.text((MemorySegment) LAST_ERROR.invokeExact());
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }
}
