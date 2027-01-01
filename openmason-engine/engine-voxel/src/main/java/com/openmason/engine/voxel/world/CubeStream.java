package com.openmason.engine.voxel.world;

import com.openmason.engine.voxel.abi.VoxelWorldAbi;
import com.openmason.engine.voxel.abi.VoxelWorldAbi.cv_budget;
import com.openmason.engine.voxel.abi.VoxelWorldAbi.cv_center;
import com.openmason.engine.voxel.abi.VoxelWorldAbi.cv_stream_desc;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.ref.Cleaner;
import java.util.List;

import static com.openmason.engine.voxel.world.CendaVoxelWorld.ADDR;
import static com.openmason.engine.voxel.world.CendaVoxelWorld.I32;
import static com.openmason.engine.voxel.world.CendaVoxelWorld.I64;
import static com.openmason.engine.voxel.world.CendaVoxelWorld.failure;
import static com.openmason.engine.voxel.world.CendaVoxelWorld.isNeed;
import static com.openmason.engine.voxel.world.CendaVoxelWorld.needed;

/**
 * The native streamer of a {@link CubeWorld} ({@code cv_stream}, OpenMason #121): decides which cubes exist
 * around the viewers (surface-following shape, {@link StreamCenter}), loads them from a {@link CubeStore} or
 * generates them with the game's native generator on its own worker pool, populates them (2x2x2 rule),
 * meshes them into GPU-ready records, saves and unloads them, and reports it all as {@link StreamEvents}.
 * Rules: {@code voxel_world.h} "STREAMER RULES". Java only marshals.
 *
 * <p><b>Modes.</b> {@link #create} with a generator (a native {@code cv_generator*} the game's worldgen lib
 * exports) is the authority (server / singleplayer). {@link #createRemote} has no generator: cubes arrive
 * through {@link CubeWorld#decode} (+ {@link CubeWorld#decodeColumn}) from the host, {@link #missing} says
 * what to request; meshing, events and unloading are the same, nothing is saved.
 *
 * <p><b>Threads.</b> {@link #tick}, {@link #mesh} and {@link #releaseMesh} on the OWNER thread only (the one
 * that owns the world's game state; it receives the events). {@link #setCenters}, {@link #stats},
 * {@link #missing} and {@link #saveAll} from any thread. {@link #close} must not race other calls and must
 * run before the world and the store are closed. The stream owns the world's dirty set (the host must not
 * call {@link CubeWorld#drainDirty} while a stream runs).
 *
 * <p><b>The world's surface.</b> Create the world with {@link CubeWorld#createForGenerator}(…, generator) so
 * known air, the visibility walk and never-generated columns agree with the generator (the world then calls the
 * generator's {@code column_surface} natively, no upcall).
 */
public final class CubeStream implements AutoCloseable {

    /** Event types ({@code CV_EV_*}). */
    public static final int EV_INSTALLED = VoxelWorldAbi.CV_EV_INSTALLED;
    public static final int EV_UNLOAD_PENDING = VoxelWorldAbi.CV_EV_UNLOAD_PENDING;
    public static final int EV_UNLOADED = VoxelWorldAbi.CV_EV_UNLOADED;
    public static final int EV_REMESHED = VoxelWorldAbi.CV_EV_REMESHED;
    public static final int EV_COLUMN_READY = VoxelWorldAbi.CV_EV_COLUMN_READY;
    public static final int EV_COLUMN_UNREADY = VoxelWorldAbi.CV_EV_COLUMN_UNREADY;
    /**
     * {@code CV_EV_CHANGED}: an installed cube's content changed after its INSTALLED event - a population
     * finished writing into it, or a write since the last tick (edits, decodes over it). At most once per cube
     * per tick, sent in meshing and {@link #NO_MESH} streams alike: the physics / host-cache invalidation
     * signal (REMESHED is not). Rules: {@code voxel_world.h} "CHANGED". Libraries older than 2026-11-17 never
     * send it.
     */
    public static final int EV_CHANGED = VoxelWorldAbi.CV_EV_CHANGED;
    /**
     * {@code CV_EV_UNLOAD_CANCELLED} (added 2026-12-03): a cube that got {@link #EV_UNLOAD_PENDING} was wanted again
     * before it went and stays - no {@link #EV_UNLOADED} follows that pending. Undo what the host gave up at
     * UNLOAD_PENDING (entities removed, state frozen); mesh, blob and content are unchanged. Libraries older than
     * 2026-12-03 never send it.
     */
    public static final int EV_UNLOAD_CANCELLED = VoxelWorldAbi.CV_EV_UNLOAD_CANCELLED;

    /** Mesh flags ({@code CV_MESH_*}). */
    public static final int MESH_SMOOTH_LIGHTING = VoxelWorldAbi.CV_MESH_SMOOTH_LIGHTING;
    public static final int MESH_GREEDY = VoxelWorldAbi.CV_MESH_GREEDY;
    /** {@code CV_MESH_DETAIL}: {@link BlockFlags#DETAIL} blocks draw their model (streams set it per cube). */
    public static final int MESH_DETAIL = VoxelWorldAbi.CV_MESH_DETAIL;
    /**
     * {@code CV_STREAM_NO_MESH} (or it into the mesh flags): the stream never builds GPU meshes (server /
     * integrated world). No REMESHED events; {@link #EV_CHANGED} still reports content changes and
     * COLUMN_READY means "every band cube installed and complete". An older library ignores the bit and meshes.
     */
    public static final int NO_MESH = 0x80000000;

    private static final Cleaner CLEANER = Cleaner.create();

    private final CubeWorld world;
    private final Cleaner.Cleanable cleanable;
    private final Arena arena = Arena.ofShared();   // owner-side scratch, freed by close()
    private final MemorySegment eventsOut;
    private final MemorySegment budgetSeg;
    private final StreamEvents events = new StreamEvents();
    private volatile MemorySegment stream;

    private CubeStream(CubeWorld world, CubeStore store, MemorySegment generator, int workerThreads, int meshFlags) {
        this.world = world;
        try (Arena a = Arena.ofConfined()) {
            MemorySegment desc = a.allocate(CendaVoxelWorld.STREAM_DESC_BYTES, 8);
            cv_stream_desc.set_store(desc, store == null ? MemorySegment.NULL : store.pointer());
            cv_stream_desc.set_generator(desc, generator == null ? MemorySegment.NULL : generator);
            cv_stream_desc.set_worker_threads(desc, workerThreads);
            cv_stream_desc.set_mesh_flags(desc, meshFlags);
            MemorySegment s = VoxelWorldAbi.cv_stream_create(world.pointer(), desc);
            if (s.equals(MemorySegment.NULL)) {
                throw new IllegalArgumentException("cv_stream_create failed: " + CendaVoxelWorld.lastError());
            }
            this.stream = s;
        } catch (Throwable t) {
            arena.close();
            throw t;
        }
        this.eventsOut = arena.allocate(ADDR);
        this.budgetSeg = arena.allocate(StreamBudget.BYTES, 8);
        // The action keeps the world and store reachable, so their own cleaners never run first.
        this.cleanable = CLEANER.register(this, new Destroy(stream, world, store));
    }

    /**
     * A streamer that generates and (with a store) loads and saves.
     *
     * @param world         the world (created with {@link CubeWorld#createForGenerator}(…, generator))
     * @param store         the region store, or null (nothing is loaded or saved)
     * @param generator     a native {@code cv_generator*} (the game lib's, or {@link #createTestGenerator});
     *                      it must outlive the stream
     * @param workerThreads worker threads ({@code <= 0}: hardware threads - 2, at least 1)
     * @param meshFlags     {@link #MESH_SMOOTH_LIGHTING} | {@link #MESH_GREEDY}, or {@link #NO_MESH}
     */
    public static CubeStream create(CubeWorld world, CubeStore store, MemorySegment generator, int workerThreads,
                                    int meshFlags) {
        if (world == null || generator == null || generator.equals(MemorySegment.NULL)) {
            throw new IllegalArgumentException("world and generator are required (createRemote for clients)");
        }
        return new CubeStream(world, store, generator, workerThreads, meshFlags);
    }

    /** A REMOTE (client) streamer: no generation, loading or saving; the host decodes cubes into the world. */
    public static CubeStream createRemote(CubeWorld world, int workerThreads, int meshFlags) {
        if (world == null) throw new IllegalArgumentException("world is required");
        return new CubeStream(world, null, null, workerThreads, meshFlags);
    }

    private record Destroy(MemorySegment stream, CubeWorld world, CubeStore store) implements Runnable {
        @Override
        public void run() {
            try {
                VoxelWorldAbi.cv_stream_destroy(stream);
            } catch (Throwable ignored) {
                // releasing at exit
            }
        }
    }

    /** The native {@code cv_stream}, for a host that ticks it itself: valid until this stream is closed. */
    public MemorySegment pointer() {
        MemorySegment s = stream;
        if (s == null) throw new IllegalStateException("CubeStream is closed");
        return s;
    }

    /** The world this stream fills. */
    public CubeWorld world() {
        return world;
    }

    /** Saves everything (when a store exists), waits for the workers and destroys the stream. */
    @Override
    public void close() {
        if (stream != null) {
            stream = null;
            cleanable.clean();
            arena.close();
        }
    }

    // ---- viewers ------------------------------------------------------------------------------------------------

    /** Replaces the viewer set (any thread). Server: one per player; client: one; empty: unload everything. */
    public void setCenters(List<StreamCenter> centers) {
        try (Arena a = Arena.ofConfined()) {
            int n = centers.size();
            MemorySegment seg = n == 0 ? MemorySegment.NULL : a.allocate(StreamCenter.BYTES * n, 8);
            for (int i = 0; i < n; i++) {
                StreamCenter c = centers.get(i);
                long o = i * StreamCenter.BYTES;
                cv_center.set_x(seg, o, c.x());
                cv_center.set_y(seg, o, c.y());
                cv_center.set_z(seg, o, c.z());
                cv_center.set_radius_h(seg, o, c.radiusH());
                cv_center.set_radius_v(seg, o, c.radiusV());
                cv_center.set_band_below(seg, o, c.bandBelow());
                cv_center.set_band_above(seg, o, c.bandAbove());
            }
            int r = VoxelWorldAbi.cv_stream_set_centers(pointer(), seg, n);
            if (r < 0) throw failure("cv_stream_set_centers", r);
        }
    }

    public void setCenters(StreamCenter... centers) {
        setCenters(List.of(centers));
    }

    // ---- owner tick ---------------------------------------------------------------------------------------------

    /**
     * OWNER THREAD. Installs finished work within the budget, schedules new work, unloads, hands out meshes.
     * The returned view is reused and valid until the next tick.
     */
    public StreamEvents tick(StreamBudget budget) {
        StreamBudget b = budget == null ? StreamBudget.UNLIMITED : budget;
        cv_budget.set_max_installs(budgetSeg, b.maxInstalls());
        cv_budget.set_max_meshes(budgetSeg, b.maxMeshes());
        cv_budget.set_max_mesh_bytes(budgetSeg, b.maxMeshBytes());
        cv_budget.set_max_unloads(budgetSeg, b.maxUnloads());
        int n = VoxelWorldAbi.cv_stream_tick(pointer(), budgetSeg, eventsOut);
        if (n < 0) throw failure("cv_stream_tick", n);
        events.reset(eventsOut.get(ADDR, 0), n);
        return events;
    }

    /** OWNER THREAD. The mesh of a REMESHED event of the current tick (see {@link StreamMesh} lifetime). */
    public StreamMesh mesh(int slot) {
        MemorySegment m = VoxelWorldAbi.cv_stream_mesh(pointer(), slot);
        if (m.equals(MemorySegment.NULL)) throw new IllegalArgumentException("no mesh in slot " + slot + " this tick");
        return new StreamMesh(m);
    }

    /** OWNER THREAD. Returns a mesh's memory before the next tick (optional: the tick releases the rest). */
    public void releaseMesh(int slot) {
        VoxelWorldAbi.cv_stream_release_mesh(pointer(), slot);
    }

    /**
     * Re-meshes every installed cube ({@code cv_stream_remesh_all}) after a mesh-configuration change nothing
     * dirties ({@link CubeWorld#setBlockFaces}, models, fluids, face rules) or to make sure no mesh built from
     * old tables is still handed out (e.g. a leaf-transparency setting; {@link CubeWorld#setBlockTable} itself
     * already re-meshes through the dirty set). Nearest first through the normal budgets; every cube with
     * geometry comes back once as REMESHED. Owner thread (it waits for a running tick).
     *
     * @return the number of cubes queued (0 for a {@link #NO_MESH} stream)
     */
    public long remeshAll() {
        long n = VoxelWorldAbi.cv_stream_remesh_all(pointer());
        if (n < 0) throw failure("cv_stream_remesh_all", n);
        return n;
    }

    /**
     * Re-meshes ONE installed cube ({@code cv_stream_remesh_cube}, added 2026-12-03) for a host that could not use
     * a mesh it was handed (a failed GPU upload) and so holds none: a non-empty rebuild comes back as REMESHED
     * through the normal queue and budgets. Owner thread.
     *
     * @return true when queued (or already queued / in flight); false when the cube is not an installed stream
     *         cube, or the stream is {@link #NO_MESH}
     */
    public boolean remeshCube(long cx, long cy, long cz) {
        int rc = VoxelWorldAbi.cv_stream_remesh_cube(pointer(), cx, cy, cz);
        if (rc < 0) throw failure("cv_stream_remesh_cube", rc);
        return rc == 1;
    }

    /**
     * Detail radius ({@code cv_stream_set_detail_radius}): cubes whose box lies within {@code radiusBlocks} of a
     * viewer mesh {@link BlockFlags#DETAIL} blocks as their model, the others as cube faces (a cube keeps its
     * detail mesh up to radius + 8). Moving the viewers re-meshes only the cubes holding exposed detail blocks
     * that crossed the radius. Negative (the default) = detail everywhere. Owner thread.
     */
    public void setDetailRadius(int radiusBlocks) {
        int rc = VoxelWorldAbi.cv_stream_set_detail_radius(pointer(), radiusBlocks);
        if (rc < 0) throw failure("cv_stream_set_detail_radius", rc);
    }

    // ---- any thread ----------------------------------------------------------------------------------------------

    /** Saves every changed cube and column and commits the store (blocking; waits for a running tick). */
    public void saveAll() {
        int r = VoxelWorldAbi.cv_stream_save_all(pointer());
        if (r < 0) throw failure("cv_stream_save_all", r);
    }

    public StreamStats stats() {
        try (Arena a = Arena.ofConfined()) {
            MemorySegment s = a.allocate(CendaVoxelWorld.STREAM_STATS_BYTES, 8);
            VoxelWorldAbi.cv_stream_stats_get(pointer(), s);
            return StreamStats.read(s);
        }
    }

    /**
     * The prioritized wanted-but-absent cubes of the latest plan as (cx, cy, cz) triples, nearest first: in
     * REMOTE mode what the host should request from the server.
     */
    public long[] missing() {
        try (Arena a = Arena.ofConfined()) {
            long cap = 256;
            for (;;) {
                MemorySegment out = a.allocate(cap * 3 * 8, 8);
                long n = VoxelWorldAbi.cv_stream_missing(pointer(), out, cap);
                if (isNeed(n)) {
                    cap = needed(n) + 64;
                    continue;
                }
                if (n < 0) throw failure("cv_stream_missing", n);
                return out.asSlice(0, n * 3 * 8).toArray(I64);
            }
        }
    }

    // ---- generators ------------------------------------------------------------------------------------------------

    /**
     * TESTS ONLY: the engine's toy generator ({@code cv_test_toy_generator_create}: sea, cliff plateau with a
     * tunnel, overhang, trees by population; ids 0 air, 1 stone, 2 grass, 3 water, 4 log, 5 leaves). Free it
     * with {@link #destroyTestGenerator} after every stream using it closed.
     */
    public static MemorySegment createTestGenerator(long seed) {
        MemorySegment g = VoxelWorldAbi.cv_test_toy_generator_create(seed);
        if (g.equals(MemorySegment.NULL)) throw new IllegalStateException("toy generator allocation failed");
        return g.reinterpret(CendaVoxelWorld.GENERATOR_BYTES);
    }

    public static void destroyTestGenerator(MemorySegment generator) {
        VoxelWorldAbi.cv_test_toy_generator_destroy(generator);
    }

    /** The same as {@link CendaVoxelWorld#isAvailable}. */
    public static boolean isAvailable() {
        return CendaVoxelWorld.isAvailable();
    }
}
