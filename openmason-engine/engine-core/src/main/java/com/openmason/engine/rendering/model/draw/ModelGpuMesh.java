package com.openmason.engine.rendering.model.draw;

import com.openmason.engine.cenda.NativeApi;
import com.openmason.engine.diagnostics.GpuMemoryTracker;
import com.openmason.engine.rendering.shaders.ShaderProgram;
import com.openmason.engine.rig.PackedSkin;
import com.openmason.engine.rig.RigMorphs;
import org.lwjgl.opengl.GL11;
import org.lwjgl.opengl.GL13;
import org.lwjgl.opengl.GL31;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.invoke.MethodHandle;

import static com.openmason.engine.rendering.model.draw.ModelDraw.*;

/**
 * A model's buffers on the GPU ({@code mmd_mesh}): positions, UVs, indices, skin, corner normals and shape keys, edited in
 * place or uploaded once. The engine's passes ({@link ModelRenderer}, the voxel module's shadow pass) draw from it; a pass
 * of the host's own binds {@link #vao()} and, for {@link ModelSkinGlsl}, {@link #bindSkinInfluences} and
 * {@link #bindMorphs}.
 *
 * <p>Positions and UVs lie in buffers of their own, so an edit that only moves vertices sends 12 bytes a corner, and a
 * range of them only that range. All methods except the accessors need a current GL context.
 */
public final class ModelGpuMesh implements AutoCloseable {

    private static final MethodHandle CREATE = maker("mmd_mesh_create", I32);
    private static final MethodHandle DESTROY = destroyer("mmd_mesh_destroy");
    private static final MethodHandle POSITIONS = status("mmd_mesh_positions", ADDR, ADDR, I32, I32, I32);
    private static final MethodHandle UVS = status("mmd_mesh_uvs", ADDR, ADDR, I32, I32, I32);
    private static final MethodHandle NORMALS = status("mmd_mesh_normals", ADDR, ADDR, I32, I32, I32);
    private static final MethodHandle INDICES = status("mmd_mesh_indices", ADDR, ADDR, I32);
    private static final MethodHandle SKIN = status("mmd_mesh_skin", ADDR, ADDR, I32, ADDR, I32);
    private static final MethodHandle MORPHS = status("mmd_mesh_morphs", ADDR, ADDR);
    private static final MethodHandle WEIGHTS = status("mmd_mesh_weights", ADDR, ADDR, I32);
    private static final MethodHandle INFO = status("mmd_mesh_info_of", ADDR, ADDR);

    private static final int HAS_SKIN = 1, HAS_NORMALS = 2, HAS_MORPHS = 4, HAS_MORPH_NORMALS = 8, HAS_RINGS = 16;
    /** Into {@code buffer_textures}: the units from {@link ModelSkinGlsl#INFLUENCES_UNIT} up. */
    private static final int INFLUENCES = 0, RECORDS = 1, WEIGHT_LIST = 3, RINGS = 4, TEXTURES = 8;

    private final GpuMemoryTracker.Category category;
    private final Arena arena = Arena.ofConfined();
    private final MemorySegment info = arena.allocate(64, 8);
    private MemorySegment ptr;
    private RigMorphs morphs;
    private float[] clampedWeights, defaultWeights;
    private long trackedBytes;
    /** Grow-only: a drag sends its positions every frame. */
    private Arena stagingArena = Arena.ofConfined();
    private MemorySegment staging = stagingArena.allocate(4096, 8);

    /**
     * @param dynamic  true for meshes edited in place (editor), false for upload-once assets
     * @param category GPU memory tracker category to account the buffers under
     */
    public ModelGpuMesh(boolean dynamic, GpuMemoryTracker.Category category) {
        this.category = category;
        API.require();
        try {
            ptr = made((MemorySegment) CREATE.invokeExact(dynamic ? 1 : 0));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    // ---- what it holds ----

    /** True once {@link #upload} (or any update) created the GL objects. */
    public boolean isCreated() {
        return vao() != 0;
    }

    /** VAO to bind for drawing; 0 before the first upload. */
    public int vao() {
        return info.get(I32, 16);
    }

    /** Number of vertices (corners) in the position buffer. */
    public int vertexCount() {
        return info.get(I32, 52);
    }

    /** Number of indices in the element buffer. */
    public int indexCount() {
        return info.get(I32, 56);
    }

    private boolean has(int what) {
        return (info.get(I32, 60) & what) != 0;
    }

    private int texture(int which) {
        return info.get(I32, 20 + which * 4L);
    }

    public boolean hasSkin() {
        return has(HAS_SKIN);
    }

    /** Whether it has corner normals; without, every corner shades flat. */
    public boolean hasNormals() {
        return has(HAS_NORMALS);
    }

    public boolean hasMorphs() {
        return has(HAS_MORPHS);
    }

    /** The uploaded shape keys, or null. */
    public RigMorphs morphs() {
        return morphs;
    }

    public boolean morphsHaveNormals() {
        return has(HAS_MORPH_NORMALS);
    }

    /** True when some vertices need the skinned normal rings ({@code shaders/model/normal.glsl}, OpenMason #180). */
    public boolean hasNormalRings() {
        return has(HAS_RINGS);
    }

    /** The influence buffer texture (0 without a skin). */
    public int skinInfluenceTexture() {
        return texture(INFLUENCES);
    }

    /** The shape keys' record buffer texture ({@code shaders/model/morph.glsl}); 0 without morphs. */
    public int morphRecordTexture() {
        return texture(RECORDS);
    }

    /** Total bytes sent to the GPU by this mesh since creation. */
    public long uploadedBytes() {
        return info.get(I64, 8);
    }

    // ---- uploads ----

    /** Full upload of all three buffers. */
    public void upload(float[] positions, float[] uvs, int[] indices) {
        updatePositions(positions);
        updateUvs(uvs);
        updateIndices(indices);
    }

    /** Replace the position buffer ({@code x,y,z} per corner). */
    public void updatePositions(float[] positions) {
        int corners = positions == null ? 0 : positions.length / 3;
        floats(POSITIONS, positions, 3, 0, corners, corners);
    }

    /** Replace the UV buffer ({@code u,v} per corner). */
    public void updateUvs(float[] uvs) {
        int corners = uvs == null ? 0 : uvs.length / 2;
        floats(UVS, uvs, 2, 0, corners, corners);
    }

    /**
     * Corners {@code [first, first + count)} of {@code positions} (a drag sends the ones it moved); all of them while the
     * buffer holds another number.
     */
    public void updatePositionRange(float[] positions, int first, int count) {
        if (positions == null || positions.length != vertexCount() * 3) {
            updatePositions(positions);
            return;
        }
        range(POSITIONS, positions, 3, first, count);
    }

    /** {@link #updatePositionRange} for the UV buffer. */
    public void updateUvRange(float[] uvs, int first, int count) {
        // The UVs go up with the positions they belong to.
        if (uvs == null || uvs.length != vertexCount() * 2 || uvCorners != vertexCount()) {
            updateUvs(uvs);
            return;
        }
        range(UVS, uvs, 2, first, count);
    }

    private int uvCorners, normalCorners;

    private void range(MethodHandle update, float[] data, int perCorner, int first, int count) {
        int total = data.length / perCorner;
        int from = Math.max(0, first), to = Math.min(total, first + count);
        if (to > from) floats(update, data, perCorner, from, to - from, total);
    }

    private void floats(MethodHandle update, float[] data, int perCorner, int first, int count, int total) {
        MemorySegment from = stage(4L * perCorner * count);
        if (count > 0) MemorySegment.copy(data, first * perCorner, from, F32, 0, count * perCorner);
        send(update, from, first, count, total);
        if (update == UVS) uvCorners = total;
    }

    /**
     * Per-vertex octahedral normals (2 x int16 a vertex, {@code shaders/model/normal.glsl}; its "flat" value marks a
     * flat-shaded corner). Null (or empty) removes them: every corner then shades flat.
     */
    public void updateNormals(short[] octNormals) {
        int corners = octNormals == null ? 0 : octNormals.length / 2;
        shorts(octNormals, 0, corners, corners);
    }

    /** {@link #updateNormals} for corners {@code [first, first + count)}; all while the buffer holds another number. */
    public void updateNormalsRange(short[] octNormals, int first, int count) {
        int total = octNormals == null ? 0 : octNormals.length / 2;
        if (total == 0 || total != normalCorners) {
            updateNormals(octNormals);
            return;
        }
        int from = Math.max(0, first), to = Math.min(total, first + count);
        if (to > from) shorts(octNormals, from, to - from, total);
    }

    private void shorts(short[] data, int first, int count, int total) {
        MemorySegment from = stage(4L * count);
        if (count > 0) MemorySegment.copy(data, first * 2, from, I16, 0, count * 2);
        send(NORMALS, from, first, count, total);
        normalCorners = total;
    }

    private void send(MethodHandle update, MemorySegment data, int first, int count, int total) {
        requireGl();
        try {
            check((int) update.invokeExact(live(), data, first, count, total));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
        refresh();
    }

    /** Replace the element buffer. */
    public void updateIndices(int[] indices) {
        requireGl();
        int count = indices == null ? 0 : indices.length;
        MemorySegment from = stage(4L * count);
        if (count > 0) MemorySegment.copy(indices, 0, from, I32, 0, count);
        try {
            check((int) INDICES.invokeExact(live(), from, count));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
        refresh();
    }

    /**
     * The skin ({@link PackedSkin}), after positions and indices: a mesh that is uploaded once also gets its normal rings
     * from them. Null removes it.
     */
    public void updateSkin(PackedSkin skin) {
        requireGl();
        MemorySegment ranges = MemorySegment.NULL, influences = MemorySegment.NULL;
        int vertices = 0, records = 0;
        if (skin != null) {
            vertices = skin.vertexCount();
            records = skin.influenceCount();
            ranges = stage(8L * vertices + 4L * records);
            influences = ranges.asSlice(8L * vertices);
            MemorySegment.copy(skin.ranges(), 0, ranges, I32, 0, vertices * 2);
            MemorySegment.copy(skin.influences(), 0, influences, I16, 0, records * 2);
        }
        try {
            check((int) SKIN.invokeExact(live(), ranges, vertices, influences, records));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
        refresh();
    }

    /**
     * The shape keys, their weights at the defaults. Null (or no targets) removes them.
     *
     * @throws IllegalArgumentException when the targets cover another vertex count than the position buffer
     */
    public void updateMorphs(RigMorphs targets) {
        requireGl();
        RigMorphs next = targets == null || targets.targetCount() == 0 ? null : targets;
        MemorySegment handle = next == null ? MemorySegment.NULL : next.nativeHandle();
        try {
            check((int) MORPHS.invokeExact(live(), handle));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
        morphs = next;  // the native mesh reads it for as long as it is set
        clampedWeights = next == null ? null : new float[next.targetCount()];
        defaultWeights = next == null ? null : next.defaultWeights();
        refresh();
    }

    /** {@code weights} (null = every target's default) clamped to each target's range; null without morphs. Reused. */
    public float[] clampedMorphWeights(float[] weights) {
        return morphs == null ? null : morphs.clampWeights(weights == null ? defaultWeights : weights, clampedWeights);
    }

    /** The shape keys' weights for draws of the host's own (null = the defaults); {@link ModelRenderer} sends its own. */
    public void uploadMorphWeights(float[] weights) {
        if (morphs == null) return;
        MemorySegment from = MemorySegment.NULL;
        int count = 0;
        if (weights != null) {
            count = weights.length;
            from = stage(4L * count);
            MemorySegment.copy(weights, 0, from, F32, 0, count);
        }
        try {
            check((int) WEIGHTS.invokeExact(live(), from, count));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
        refresh();
    }

    // ---- for passes of the host's own ----

    /**
     * Binds the influence buffer texture to {@code unit}, and what normal rings there are to their units (the active unit
     * is 0 after); no-op without a skin.
     */
    public void bindSkinInfluences(int unit) {
        if (!hasSkin()) return;
        bind(unit, texture(INFLUENCES));
        for (int t = RINGS; hasNormalRings() && t < TEXTURES; t++) bind(ModelSkinGlsl.INFLUENCES_UNIT + t, texture(t));
        GL13.glActiveTexture(GL13.GL_TEXTURE0);
    }

    /** Binds the shape keys' buffer textures to their units (the active unit is 0 after); no-op without morphs. */
    public void bindMorphs() {
        if (morphs == null) return;
        for (int t = RECORDS; t <= WEIGHT_LIST; t++) bind(ModelSkinGlsl.INFLUENCES_UNIT + t, texture(t));
        GL13.glActiveTexture(GL13.GL_TEXTURE0);
    }

    private static void bind(int unit, int texture) {
        GL13.glActiveTexture(GL13.GL_TEXTURE0 + unit);
        GL11.glBindTexture(GL31.GL_TEXTURE_BUFFER, texture);
    }

    /** Sends the weights, binds the shape keys and switches the bound program's morphing on; false without morphs. */
    public boolean beginMorphs(ShaderProgram program, float[] weights) {
        if (morphs == null) return false;
        uploadMorphWeights(weights);
        bindMorphs();
        program.setBool("u_morphed", true);
        program.setBool("u_morphNormals", morphsHaveNormals());
        return true;
    }

    /** Switches the bound program's morphing off. */
    public static void endMorphs(ShaderProgram program) {
        program.setBool("u_morphed", false);
        program.setBool("u_morphNormals", false);
        unbindMorphs();
    }

    /** Unbinds the three morph units (active unit 0 after). */
    public static void unbindMorphs() {
        for (int t = RECORDS; t <= WEIGHT_LIST; t++) bind(ModelSkinGlsl.INFLUENCES_UNIT + t, 0);
        GL13.glActiveTexture(GL13.GL_TEXTURE0);
    }

    // ---- the rest ----

    MemorySegment pointer() {
        return live();
    }

    private MemorySegment live() {
        if (ptr == null) throw new IllegalStateException("the model mesh is closed");
        return ptr;
    }

    private MemorySegment stage(long bytes) {
        if (staging.byteSize() < bytes) {
            Arena larger = Arena.ofConfined();
            staging = larger.allocate(Math.max(bytes, staging.byteSize() * 2), 8);
            stagingArena.close();
            stagingArena = larger;
        }
        return staging;
    }

    private void refresh() {
        try {
            check((int) INFO.invokeExact(live(), info));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
        track(info.get(I64, 0));
    }

    private void track(long bytes) {
        GpuMemoryTracker tracker = GpuMemoryTracker.getInstance();
        if (bytes > trackedBytes) tracker.track(category, bytes - trackedBytes);
        if (bytes < trackedBytes) tracker.untrack(category, trackedBytes - bytes);
        trackedBytes = bytes;
    }

    /** Delete the GL objects and release the tracked memory. Safe to call twice. */
    @Override
    public void close() {
        if (ptr == null) return;
        try {
            DESTROY.invokeExact(ptr);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        } finally {
            ptr = null;
            morphs = null;
            info.fill((byte) 0);
            track(0);
            stagingArena.close();
        }
    }
}
