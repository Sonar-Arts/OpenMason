package com.openmason.engine.voxel.world;

import com.openmason.engine.voxel.abi.VoxelWorldAbi.cv_lod_mesh;

import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;

import static com.openmason.engine.voxel.world.CendaVoxelWorld.ADDR;
import static com.openmason.engine.voxel.world.CendaVoxelWorld.I32;
import static com.openmason.engine.voxel.world.CendaVoxelWorld.I64;

/**
 * An octree LOD node mesh ({@code cv_lod_mesh}): 16-byte quads (layout: voxel_world.h MESHES and UNEXPLORED LAND; decoded
 * by the host's shaders) - cell coordinates relative to the node's block {@link #originX() origin}, {@link #cellSize()}
 * blocks per cell. The segments point into native memory: valid until the next {@link CubeLod#tick} (event meshes) or the
 * thread's next {@link CubeLod#buildMesh} - upload or copy them before.
 */
public final class LodMesh {

    public static final int QUAD_BYTES = 16;

    private static final ValueLayout.OfFloat F32 = ValueLayout.JAVA_FLOAT;

    private final MemorySegment m;

    LodMesh(MemorySegment mesh) {
        this.m = mesh.reinterpret(CendaVoxelWorld.LOD_MESH_BYTES);
    }

    /** The native {@code cv_lod_mesh}, for the engine's terrain pass: valid as long as this mesh. */
    public MemorySegment pointer() {
        return m;
    }

    public int level() {
        return cv_lod_mesh.get_level(m);
    }

    /** Blocks per cell ({@code 1 << level}). */
    public int cellSize() {
        return cv_lod_mesh.get_cell_size(m);
    }

    public long nx() {
        return cv_lod_mesh.get_nx(m);
    }

    public long ny() {
        return cv_lod_mesh.get_ny(m);
    }

    public long nz() {
        return cv_lod_mesh.get_nz(m);
    }

    /** Block coordinates of the node's min corner. */
    public long originX() {
        return cv_lod_mesh.get_origin(m, 0);
    }

    public long originY() {
        return cv_lod_mesh.get_origin(m, 1);
    }

    public long originZ() {
        return cv_lod_mesh.get_origin(m, 2);
    }

    public int quadCount() {
        return cv_lod_mesh.get_quad_count(m);
    }

    /** Terrain records ({@code quadCount * 16} bytes; empty when none). */
    public MemorySegment quads() {
        return records(cv_lod_mesh.get_quads(m), quadCount());
    }

    public int waterCount() {
        return cv_lod_mesh.get_water_count(m);
    }

    /** Fluid top records ({@code waterCount * 16} bytes; empty when none). */
    public MemorySegment water() {
        return records(cv_lod_mesh.get_water(m), waterCount());
    }

    /** Node-local bounds in cells: {min x, y, z, max x, y, z}. */
    public float[] bounds() {
        float[] b = new float[6];
        for (int i = 0; i < 6; i++) b[i] = cv_lod_mesh.get_aabb_min(m, i);
        return b;
    }

    /** Content digest of the node data the mesh was built from. */
    public long digest() {
        return cv_lod_mesh.get_digest(m);
    }

    public boolean isEmpty() {
        return (cv_lod_mesh.get_flags(m) & 1) != 0;
    }

    public long bytes() {
        return (long) (quadCount() + waterCount()) * QUAD_BYTES;
    }

    private static MemorySegment records(MemorySegment address, int count) {
        if (count <= 0 || address.equals(MemorySegment.NULL)) return MemorySegment.NULL;
        return address.reinterpret((long) count * QUAD_BYTES);
    }
}
