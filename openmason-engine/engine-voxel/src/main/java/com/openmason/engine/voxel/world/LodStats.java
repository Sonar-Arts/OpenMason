package com.openmason.engine.voxel.world;

import com.openmason.engine.voxel.abi.VoxelWorldAbi.cv_lod_stats;

import java.lang.foreign.MemorySegment;

import static com.openmason.engine.voxel.world.CendaVoxelWorld.I64;

/**
 * Counters of a {@link CubeLod} ({@code cv_lod_stats}) for the debug overlay and tests. {@code selectUsLast} is the
 * planner thread's last selection pass (it no longer runs inside the tick); {@code residentMeshBytes} = node meshes
 * the LOD holds natively (drawn, standby, being replaced); {@code plannerStates} = nodes the selection tracks;
 * {@code gridsSampledTotal} = answers of the {@link CubeLod.Source}, {@code gridsFailing} = grids it had none for, asked for
 * again later (not counted as queued).
 */
public record LodStats(long nodesCached, long cacheBytes, long nodesDirty, long jobsQueued, long jobsRunning,
                       long nodesBuiltTotal, long nodesLoadedTotal, long nodesSavedTotal, long meshesBuiltTotal,
                       long drawnNodes, long drawnBytes, long fallbackFootprints, long standbyNodes, long readyColumns,
                       long selectUsLast, long tickUsLast, long tickUsMax, long errorsTotal, long corruptTotal,
                       long residentMeshBytes, long plannerStates, long gridsSampledTotal, long gridsFailing) {

    static LodStats read(MemorySegment s) {
        return new LodStats(cv_lod_stats.get_nodes_cached(s), cv_lod_stats.get_cache_bytes(s), cv_lod_stats.get_nodes_dirty(s),
            cv_lod_stats.get_jobs_queued(s), cv_lod_stats.get_jobs_running(s), cv_lod_stats.get_nodes_built_total(s),
            cv_lod_stats.get_nodes_loaded_total(s), cv_lod_stats.get_nodes_saved_total(s),
            cv_lod_stats.get_meshes_built_total(s), cv_lod_stats.get_drawn_nodes(s), cv_lod_stats.get_drawn_bytes(s),
            cv_lod_stats.get_fallback_footprints(s), cv_lod_stats.get_standby_nodes(s), cv_lod_stats.get_ready_columns(s),
            cv_lod_stats.get_select_us_last(s), cv_lod_stats.get_tick_us_last(s), cv_lod_stats.get_tick_us_max(s),
            cv_lod_stats.get_errors_total(s), cv_lod_stats.get_corrupt_total(s), cv_lod_stats.get_resident_mesh_bytes(s),
            cv_lod_stats.get_planner_states(s), cv_lod_stats.get_grids_sampled_total(s), cv_lod_stats.get_grids_failing(s));
    }

    /** No dirty node, no queued or running job. */
    public boolean idle() {
        return nodesDirty == 0 && jobsQueued == 0 && jobsRunning == 0;
    }
}
