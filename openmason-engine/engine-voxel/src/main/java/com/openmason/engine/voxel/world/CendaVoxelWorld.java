package com.openmason.engine.voxel.world;

import com.openmason.engine.voxel.abi.VoxelWorldAbi;
import com.openmason.engine.voxel.abi.VoxelWorldAbi.cv_budget;
import com.openmason.engine.voxel.abi.VoxelWorldAbi.cv_center;
import com.openmason.engine.voxel.abi.VoxelWorldAbi.cv_event;
import com.openmason.engine.voxel.abi.VoxelWorldAbi.cv_fluid_desc;
import com.openmason.engine.voxel.abi.VoxelWorldAbi.cv_generator;
import com.openmason.engine.voxel.abi.VoxelWorldAbi.cv_gpu_mesh;
import com.openmason.engine.voxel.abi.VoxelWorldAbi.cv_host_cell;
import com.openmason.engine.voxel.abi.VoxelWorldAbi.cv_lod_budget;
import com.openmason.engine.voxel.abi.VoxelWorldAbi.cv_lod_desc;
import com.openmason.engine.voxel.abi.VoxelWorldAbi.cv_lod_event;
import com.openmason.engine.voxel.abi.VoxelWorldAbi.cv_lod_mesh;
import com.openmason.engine.voxel.abi.VoxelWorldAbi.cv_lod_policy;
import com.openmason.engine.voxel.abi.VoxelWorldAbi.cv_lod_source;
import com.openmason.engine.voxel.abi.VoxelWorldAbi.cv_lod_stats;
import com.openmason.engine.voxel.abi.VoxelWorldAbi.cv_lod_viewer;
import com.openmason.engine.voxel.abi.VoxelWorldAbi.cv_mesh_out;
import com.openmason.engine.voxel.abi.VoxelWorldAbi.cv_model_quad;
import com.openmason.engine.voxel.abi.VoxelWorldAbi.cv_quad;
import com.openmason.engine.voxel.abi.VoxelWorldAbi.cv_stream_desc;
import com.openmason.engine.voxel.abi.VoxelWorldAbi.cv_stream_stats;
import com.openmason.engine.voxel.abi.VoxelWorldAbi.cv_world_desc;

import java.lang.foreign.AddressLayout;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;

/**
 * What the callers of {@link VoxelWorldAbi} share ({@code cv_*} in {@code libcenda_kernels}, contract in
 * {@code cenda/native/kernels/include/cenda/voxel_world.h}, OpenMason #141/#143/#144/#120): whether the library is there, and
 * its error codes as exceptions. {@link CubeWorld}, {@link CubeStore} and {@link CubeMesh} are the API.
 *
 * <p>The voxel world has no Java fallback: when the library is missing or of another version, {@link #isAvailable()} is
 * false, {@link #unavailableReason()} says why, and {@link CubeWorld#create} throws with that reason.
 */
public final class CendaVoxelWorld {

    static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT;
    static final ValueLayout.OfLong I64 = ValueLayout.JAVA_LONG;
    static final ValueLayout.OfShort I16 = ValueLayout.JAVA_SHORT;
    static final ValueLayout.OfChar U16 = ValueLayout.JAVA_CHAR;
    static final AddressLayout ADDR = ValueLayout.ADDRESS;

    // struct sizes (voxel_world.h, checked with offsetof on the C side)
    static final long WORLD_DESC_BYTES = cv_world_desc.BYTES;
    static final long QUAD_BYTES = cv_quad.BYTES;
    static final long HOST_CELL_BYTES = cv_host_cell.BYTES;
    static final long MESH_OUT_BYTES = cv_mesh_out.BYTES;
    static final long MODEL_QUAD_BYTES = cv_model_quad.BYTES;
    static final long FLUID_DESC_BYTES = cv_fluid_desc.BYTES;
    static final long GPU_MESH_BYTES = cv_gpu_mesh.BYTES;
    static final long CENTER_BYTES = cv_center.BYTES;
    static final long BUDGET_BYTES = cv_budget.BYTES;
    static final long EVENT_BYTES = cv_event.BYTES;
    static final long STREAM_DESC_BYTES = cv_stream_desc.BYTES;
    static final long STREAM_STATS_BYTES = cv_stream_stats.BYTES;
    static final long GENERATOR_BYTES = cv_generator.BYTES;
    // octree LOD (#122), checked with static_assert in lod.cpp
    static final long LOD_DESC_BYTES = cv_lod_desc.BYTES;
    static final long LOD_POLICY_BYTES = cv_lod_policy.BYTES;
    static final long LOD_VIEWER_BYTES = cv_lod_viewer.BYTES;
    static final long LOD_BUDGET_BYTES = cv_lod_budget.BYTES;
    static final long LOD_SOURCE_BYTES = cv_lod_source.BYTES;
    static final long LOD_EVENT_BYTES = cv_lod_event.BYTES;
    static final long LOD_MESH_BYTES = cv_lod_mesh.BYTES;
    static final long LOD_STATS_BYTES = cv_lod_stats.BYTES;

    static final int CUBE_CELLS = VoxelWorldAbi.CV_CUBE_CELLS;
    static final int COLUMN_CELLS = 1024;

    // error codes
    static final int OK = VoxelWorldAbi.CV_OK;
    static final int ERR_ARG = VoxelWorldAbi.CV_ERR_ARG;
    static final int ERR_MISSING = VoxelWorldAbi.CV_ERR_MISSING;
    static final int ERR_EXISTS = VoxelWorldAbi.CV_ERR_EXISTS;
    static final int ERR_CORRUPT = VoxelWorldAbi.CV_ERR_CORRUPT;
    static final int ERR_IO = VoxelWorldAbi.CV_ERR_IO;

    static boolean isNeed(long r) {
        return r <= -16;
    }

    static long needed(long r) {
        return -r - 16;
    }

    private static final String FAILURE = VoxelWorldAbi.API.failure();

    private CendaVoxelWorld() {
    }

    /** True when the native voxel world loaded and passed its handshake. */
    public static boolean isAvailable() {
        return FAILURE == null;
    }

    /** Why the native voxel world is unavailable, or null when it is available. */
    public static String unavailableReason() {
        return FAILURE;
    }

    /** Whether {@link CubeStore} works: the same as {@link #isAvailable}. */
    public static boolean hasStore() {
        return isAvailable();
    }

    /** Whether {@link CubeWorld#meshCube} works: the same as {@link #isAvailable}. */
    public static boolean hasMesher() {
        return isAvailable();
    }

    static String lastError() {
        try {
            MemorySegment text = VoxelWorldAbi.cv_last_error();
            return text.reinterpret(1024).getString(0);
        } catch (Throwable t) {
            return "unknown error";
        }
    }

    /** Turns a negative cv_* result into an exception (CV_ERR_* or an unexpected CV_NEED). */
    static RuntimeException failure(String call, long code) {
        String message = call + " failed (" + code + "): " + lastError();
        if (code == ERR_ARG) return new IllegalArgumentException(message);
        if (code == ERR_CORRUPT) return new IllegalArgumentException(message);
        if (code == ERR_IO) return new java.io.UncheckedIOException(new java.io.IOException(message));
        return new IllegalStateException(message);
    }
}
