package com.openmason.engine.voxel.terrain;

import com.openmason.engine.cenda.NativeApi;
import com.openmason.engine.diagnostics.GpuMemoryTracker;
import com.openmason.engine.rendering.CendaRender;
import com.openmason.engine.rendering.RenderOrigin;
import com.openmason.engine.rendering.lighting.MasonLights;
import com.openmason.engine.rendering.model.draw.ModelRenderer;
import com.openmason.engine.rendering.model.draw.ModelGpuMesh;
import com.openmason.engine.rendering.shadow.ShadowCascade;
import com.openmason.engine.rig.JointPalette;
import com.openmason.engine.voxel.abi.ShadowAbi;
import com.openmason.engine.voxel.abi.ShadowAbi.msd_caster;
import com.openmason.engine.voxel.abi.ShadowAbi.msd_desc;
import com.openmason.engine.voxel.abi.ShadowAbi.msd_model;
import com.openmason.engine.voxel.abi.ShadowAbi.msd_stats;
import com.openmason.engine.voxel.abi.ShadowAbi.msd_sun_settings;
import com.openmason.engine.voxel.abi.ShadowAbi.msd_sun_view;
import org.joml.Matrix4fc;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;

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

    private static final NativeApi API = ShadowAbi.API;

    /** Casts into the sun's cascades. */
    public static final int SUN = ShadowAbi.MSD_SUN;
    /** Casts into the point lights' faces. */
    public static final int POINT = ShadowAbi.MSD_POINT;

    private static final int VIEW_BYTES = (int) msd_sun_view.BYTES;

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
            msd_desc.set_block_unit(desc, blockUnit);
            msd_desc.set_quad_unit(desc, MasonTerrain.QUAD_TEXTURE_UNIT);
            msd_desc.set_model_unit(desc, ModelRenderer.JOINTS_UNIT);  // the units model draws use, and unbind
            ptr = ShadowAbi.msd_create(desc);
        }
        if (ptr.equals(MemorySegment.NULL)) throw new IllegalStateException(lastError());
    }

    // ---- casters ----

    /** Starts a frame: forgets the casters and both plans. */
    public void clearCasters() {
        wantedCount = wantedNext = 0;
        check(ShadowAbi.msd_casters_clear(live()));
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
        msd_caster.set_center(caster, 0, x);
        msd_caster.set_center(caster, 1, y);
        msd_caster.set_center(caster, 2, z);
        msd_caster.set_radius(caster, radius);
        msd_caster.set_sun_margin(caster, sunMargin);
        msd_caster.set_views(caster, passes);
        return check(ShadowAbi.msd_casters_add(live(), caster, 1));
    }

    /** The next caster a planned view sees, or -1. Each is named once a frame: give it its models now. */
    public int wanted() {
        if (wantedNext == wantedCount) {
            wantedCount = check(ShadowAbi.msd_casters_wanted(live(), wanted, 64));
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
        msd_model.set_vertex_array(model, mesh.vao());
        msd_model.set_influences(model, mesh.skinInfluenceTexture());
        msd_model.set_morph_records(model, mesh.morphRecordTexture());
        msd_model.set_joint_count(model, jointCount);
        msd_model.set_morph_count(model, weights == null ? 0 : weights.length);
        msd_model.set_range_count(model, ranges.length / 2);
        msd_model.set_ranges(model, scratch.asSlice(at));
        msd_model.set_joints(model, joints);
        msd_model.set_base(model, base == null ? MemorySegment.NULL : this.base);
        msd_model.set_morph_weights(model, weights == null ? MemorySegment.NULL : scratch.asSlice(weightsAt));
        check(ShadowAbi.msd_casters_model(live(), caster, model));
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
        msd_sun_settings.set_resolution(sun, resolution);
        msd_sun_settings.set_layers(sun, layers);
        msd_sun_settings.set_offset_factor(sun, offsetFactor);
        msd_sun_settings.set_offset_units(sun, offsetUnits);
        check(ShadowAbi.msd_sun_set(live(), sun));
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
            msd_sun_view.set_center(views, at, 0, c.centerRender.x);
            msd_sun_view.set_center(views, at, 1, c.centerRender.y);
            msd_sun_view.set_center(views, at, 2, c.centerRender.z);
            msd_sun_view.set_radius(views, at, c.radius);
            msd_sun_view.set_layer(views, at, i);
            msd_sun_view.set_reserved(views, at, 0);
        }
        check(ShadowAbi.msd_sun_plan(live(), origin(), views, count));
    }

    /**
     * Draws the planned cascades.
     *
     * @param terrain       the near world, or null for none
     * @param blockTextures the block texture array cut-out faces are tested against
     */
    public void drawSun(TerrainCubes terrain, int blockTextures) {
        requireGl();
        check(ShadowAbi.msd_sun_draw(live(), pointer(terrain), blockTextures));
        track(mapBytes);
    }

    /** Binds the map for a {@code sampler2DArrayShadow}; nothing before the first {@link #drawSun}. */
    public void bindSun(int unit) {
        requireGl();
        check(ShadowAbi.msd_sun_bind(live(), unit));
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
        check(ShadowAbi.msd_point_plan(live(), pointer(terrain), shadows.pointer(), origin(), positions, count, scratch,
            exclusions.count));
    }

    /** Draws what {@link #planPoints} planned, with the same terrain, and binds the live layers on {@code unit}. */
    public void drawPoints(TerrainCubes terrain, MasonLights.PointShadows shadows, int blockTextures, int unit) {
        requireGl();
        check(ShadowAbi.msd_point_draw(live(), pointer(terrain), shadows.pointer(), blockTextures, unit));
    }

    public Stats stats() {
        try (Arena once = Arena.ofConfined()) {
            MemorySegment s = once.allocate(48, 8);
            check(ShadowAbi.msd_stats_of(live(), s));
            return new Stats(msd_stats.get_uploaded_bytes(s), msd_stats.get_casters(s), msd_stats.get_models(s), pair(s, 16), pair(s, 24), pair(s, 32), pair(s, 40));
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
            ShadowAbi.msd_destroy(ptr);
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
        return NativeApi.text(ShadowAbi.msd_last_error());
    }
}
