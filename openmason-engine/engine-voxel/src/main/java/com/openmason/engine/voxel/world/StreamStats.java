package com.openmason.engine.voxel.world;

import com.openmason.engine.voxel.abi.VoxelWorldAbi.cv_stream_stats;

import java.lang.foreign.MemorySegment;

import static com.openmason.engine.voxel.world.CendaVoxelWorld.I64;

/**
 * Counters of a {@link CubeStream} ({@code cv_stream_stats}) for debug overlays and tests. A snapshot: fresh
 * when taken between ticks, otherwise the one of the last time the owner was idle.
 *
 * @param cubesLoaded        installed cubes the stream tracks
 * @param cubesGenerating    load/generate jobs in flight
 * @param cubesMeshing       mesh jobs in flight or queued
 * @param cubesQueued        wanted/support cubes absent from the world (latest plan)
 * @param generatedTotal     cubes generated
 * @param loadedTotal        cubes loaded from the store
 * @param savedTotal         cube records written
 * @param meshedTotal        meshes handed out (or found empty)
 * @param meshBytesPending   bytes of built meshes waiting for the hand-out budget
 * @param cubesWanted        WANTED cubes of the latest plan
 * @param cubesNeeded        WANTED + population SUPPORT cubes
 * @param populating         populations in flight or waiting
 * @param populatedTotal     populations run
 * @param installsPending    finished loads waiting for the install budget
 * @param meshesPending      built meshes waiting for the hand-out budget
 * @param unloadsPending     cubes announced or queued for unloading
 * @param unloadedTotal      cubes removed
 * @param columnsTracked     columns the stream tracks
 * @param columnsReady       columns currently READY (far LOD hidden)
 * @param walkCubes          cubes the visibility walks contributed to the latest plan
 * @param plansTotal         plans computed
 * @param planPending        1 while a plan is computing or not yet applied
 * @param planUsLast         planner time of the last plan (us)
 * @param tickUsLast         owner time of the last tick (us)
 * @param tickUsMax          longest tick so far (us)
 * @param staleMeshesTotal   meshes dropped because the cube changed while they were built
 * @param errorsTotal        store/generator/record errors
 * @param levelChangesTotal  cube level changes applied from plans (unchanged over two plans = settled)
 */
public record StreamStats(long cubesLoaded, long cubesGenerating, long cubesMeshing, long cubesQueued,
                          long generatedTotal, long loadedTotal, long savedTotal, long meshedTotal,
                          long meshBytesPending, long cubesWanted, long cubesNeeded, long populating,
                          long populatedTotal, long installsPending, long meshesPending, long unloadsPending,
                          long unloadedTotal, long columnsTracked, long columnsReady, long walkCubes,
                          long plansTotal, long planPending, long planUsLast, long tickUsLast, long tickUsMax,
                          long staleMeshesTotal, long errorsTotal, long levelChangesTotal) {

    static StreamStats read(MemorySegment s) {
        return new StreamStats(cv_stream_stats.get_cubes_loaded(s), cv_stream_stats.get_cubes_generating(s),
            cv_stream_stats.get_cubes_meshing(s), cv_stream_stats.get_cubes_queued(s), cv_stream_stats.get_generated_total(s),
            cv_stream_stats.get_loaded_total(s), cv_stream_stats.get_saved_total(s), cv_stream_stats.get_meshed_total(s),
            cv_stream_stats.get_mesh_bytes_pending(s), cv_stream_stats.get_cubes_wanted(s), cv_stream_stats.get_cubes_needed(s),
            cv_stream_stats.get_populating(s), cv_stream_stats.get_populated_total(s), cv_stream_stats.get_installs_pending(s),
            cv_stream_stats.get_meshes_pending(s), cv_stream_stats.get_unloads_pending(s),
            cv_stream_stats.get_unloaded_total(s), cv_stream_stats.get_columns_tracked(s), cv_stream_stats.get_columns_ready(s),
            cv_stream_stats.get_walk_cubes(s), cv_stream_stats.get_plans_total(s), cv_stream_stats.get_plan_pending(s),
            cv_stream_stats.get_plan_us_last(s), cv_stream_stats.get_tick_us_last(s), cv_stream_stats.get_tick_us_max(s),
            cv_stream_stats.get_stale_meshes_total(s), cv_stream_stats.get_errors_total(s),
            cv_stream_stats.get_level_changes_total(s));
    }

    /** No work in flight or waiting (plans aside). */
    public boolean workIdle() {
        return cubesGenerating == 0 && installsPending == 0 && cubesMeshing == 0 && meshesPending == 0
            && populating == 0 && unloadsPending == 0 && cubesQueued == 0;
    }
}
