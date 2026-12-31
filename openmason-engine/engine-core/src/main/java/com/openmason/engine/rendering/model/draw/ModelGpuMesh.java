package com.openmason.engine.rendering.model.draw;

import com.openmason.engine.abi.ModelDrawAbi;
import com.openmason.engine.abi.ModelDrawAbi.mmd_mesh_info;
import com.openmason.engine.diagnostics.GpuMemoryTracker;
import com.openmason.engine.entity.model.EntityGeometry;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;

import static com.openmason.engine.rendering.model.draw.ModelDraw.*;

/**
 * A model's buffers on the GPU ({@code mmd_mesh}), uploaded once: positions, UVs, indices, skin, corner normals and shape keys. The
 * engine's passes ({@link ModelRenderer}, the voxel module's shadow pass) draw from it. All but the accessors need a current GL
 * context.
 */
public final class ModelGpuMesh implements AutoCloseable {

    /** Into {@code buffer_textures}, which begin at the unit of the influences. */
    private static final int INFLUENCES = 0, MORPH_RECORDS = ModelDrawAbi.MMD_UNIT_MORPH_RECORDS - ModelDrawAbi.MMD_UNIT_INFLUENCES;

    private final Arena arena = Arena.ofConfined();
    private final MemorySegment info = mmd_mesh_info.allocate(arena);
    private MemorySegment ptr;
    /** The model its shape keys are read from. */
    private EntityGeometry model;
    private long trackedBytes;

    public ModelGpuMesh() {
        API.require();
        ptr = made(ModelDrawAbi.mmd_mesh_create(0));
    }

    /** All of a loaded model, from where it lies in native memory. */
    public void upload(EntityGeometry geometry) {
        requireGl();
        model = geometry;
        check(ModelDrawAbi.mmd_mesh_model(live(), geometry.nativeHandle()));
        refresh();
    }

    /** A mesh made in code: {@code x, y, z} and {@code u, v} a corner, three indices a triangle; no skin, every face flat. */
    public void upload(float[] positions, float[] uvs, int[] indices) {
        requireGl();
        int corners = positions.length / 3;
        if (uvs.length != corners * 2) throw new IllegalArgumentException(uvs.length + " UV numbers for " + corners + " corners");
        try (Arena once = Arena.ofConfined()) {
            check(ModelDrawAbi.mmd_mesh_positions(live(), once.allocateFrom(F32, positions), 0, corners, corners));
            check(ModelDrawAbi.mmd_mesh_uvs(live(), once.allocateFrom(F32, uvs), 0, corners, corners));
            check(ModelDrawAbi.mmd_mesh_indices(live(), once.allocateFrom(I32, indices), indices.length));
        }
        refresh();
    }

    /** True once something was uploaded. */
    public boolean isCreated() {
        return vao() != 0;
    }

    /** 0 before the first upload. */
    public int vao() {
        return mmd_mesh_info.get_vertex_array(info);
    }

    public int vertexCount() {
        return mmd_mesh_info.get_vertices(info);
    }

    public int indexCount() {
        return mmd_mesh_info.get_indices(info);
    }

    public boolean hasMorphs() {
        return (mmd_mesh_info.get_has(info) & ModelDrawAbi.MMD_MESH_MORPHS) != 0;
    }

    /** The influence buffer texture (0 without a skin). */
    public int skinInfluenceTexture() {
        return mmd_mesh_info.get_buffer_textures(info, INFLUENCES);
    }

    /** The shape keys' record buffer texture ({@code shaders/model/morph.glsl}); 0 without shape keys. */
    public int morphRecordTexture() {
        return mmd_mesh_info.get_buffer_textures(info, MORPH_RECORDS);
    }

    /** {@code weights} (null = every key's default) as a draw applies them, each in its key's range; null without shape keys. */
    public float[] clampedMorphWeights(float[] weights) {
        if (!hasMorphs()) return null;
        try (Arena once = Arena.ofConfined()) {
            MemorySegment in = weights == null ? MemorySegment.NULL : once.allocateFrom(F32, weights);
            int given = weights == null ? 0 : weights.length;
            int keys = check(ModelDrawAbi.mmd_mesh_weights_of(live(), in, given, MemorySegment.NULL, 0));
            MemorySegment out = once.allocate(F32, keys);
            check(ModelDrawAbi.mmd_mesh_weights_of(live(), in, given, out, keys));
            return out.toArray(F32);
        }
    }

    MemorySegment pointer() {
        return live();
    }

    private MemorySegment live() {
        if (ptr == null) throw new IllegalStateException("the model mesh is closed");
        return ptr;
    }

    private void refresh() {
        check(ModelDrawAbi.mmd_mesh_info_of(live(), info));
        track(mmd_mesh_info.get_bytes(info));
    }

    private void track(long bytes) {
        GpuMemoryTracker tracker = GpuMemoryTracker.getInstance();
        if (bytes > trackedBytes) tracker.track(GpuMemoryTracker.Category.ENTITY_MESH, bytes - trackedBytes);
        if (bytes < trackedBytes) tracker.untrack(GpuMemoryTracker.Category.ENTITY_MESH, trackedBytes - bytes);
        trackedBytes = bytes;
    }

    /** Safe to call twice. */
    @Override
    public void close() {
        if (ptr == null) return;
        try {
            ModelDrawAbi.mmd_mesh_destroy(ptr);
        } finally {
            ptr = null;
            model = null;
            info.fill((byte) 0);
            track(0);
        }
    }
}
