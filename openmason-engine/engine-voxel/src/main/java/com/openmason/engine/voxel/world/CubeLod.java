package com.openmason.engine.voxel.world;

import com.openmason.engine.voxel.abi.VoxelWorldAbi;
import com.openmason.engine.voxel.abi.VoxelWorldAbi.cv_lod_budget;
import com.openmason.engine.voxel.abi.VoxelWorldAbi.cv_lod_desc;
import com.openmason.engine.voxel.abi.VoxelWorldAbi.cv_lod_policy;
import com.openmason.engine.voxel.abi.VoxelWorldAbi.cv_lod_source;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;
import java.lang.ref.Cleaner;
import java.nio.file.Path;

import static com.openmason.engine.voxel.world.CendaVoxelWorld.ADDR;
import static com.openmason.engine.voxel.world.CendaVoxelWorld.I32;
import static com.openmason.engine.voxel.world.CendaVoxelWorld.I64;
import static com.openmason.engine.voxel.world.CendaVoxelWorld.failure;

/**
 * The native octree LOD of a {@link CubeWorld} ({@code cv_lod_*}, OpenMason #122; rules in voxel_world.h "LOD"):
 * level-k nodes of 32^3 cells covering {@code 32 << k} blocks, downsampled from loaded cubes, stored cube records
 * and synthesized deep rock, kept incrementally up to date, persisted per level, meshed ({@link LodMesh}),
 * and selected per frame by distance and the stream's column readiness so the drawn set always covers the view exactly
 * once: READY detail, octree nodes, or a FALLBACK footprint handed back to the host. With a {@link Source} land nobody
 * explored is drawn from the generator's surface, and FALLBACK only means "not built yet". Java only marshals.
 *
 * <p><b>Threads.</b> {@link #tick}, {@link #mesh}, {@link #noteEvents} and {@link #setColumnReady} on the OWNER
 * thread (the stream's). {@link #setView}, {@link #noteCubes}, {@link #readNode}, {@link #buildMesh},
 * {@link #waitIdle}, {@link #flush} and {@link #stats} from any thread. {@link #close} must not race other
 * calls and runs before the world and the cube store are closed.
 *
 * <p><b>Host loop</b> (per frame): {@code stream.tick} → {@code lod.noteEvents(streamEvents)} →
 * {@code lod.tick(budget)} → apply every event (SHOW: upload {@link #mesh}(slot) and fade it in; UPDATE: replace;
 * HIDE: fade out, then free; FALLBACK_ON/OFF: start / stop drawing the host's far terrain over that footprint).
 */
public final class CubeLod implements AutoCloseable {

    /** Event types ({@code CV_LOD_EV_*}). */
    public static final int EV_SHOW = 1;
    public static final int EV_UPDATE = 2;
    public static final int EV_HIDE = 3;
    public static final int EV_FALLBACK_ON = 4;
    public static final int EV_FALLBACK_OFF = 5;

    /** Block classes ({@code CV_LOD_CLASS_*}) for {@link #setBlockClasses}. */
    public static final byte CLASS_DEFAULT = 0;
    public static final byte CLASS_AIR = 1;
    public static final byte CLASS_SOLID = 2;
    public static final byte CLASS_FLUID = 3;

    /** Cell bits of {@link #readNode} ({@code CV_LOD_CELL_*}): class 0 air / 1 solid / 2 fluid, plus FULL. */
    public static final int CELL_SOLID = 1;
    public static final int CELL_FLUID = 2;
    public static final int CELL_FULL = 4;

    public static final int MAX_LEVEL = 16;

    /**
     * Creation parameters ({@code cv_lod_desc}).
     *
     * @param maxLevel        highest level built and persisted (1..16)
     * @param minY            vertical range represented (blocks); {@code minY == maxY == 0}: the world's bounds
     * @param maxY            exclusive; at most 8192 blocks above minY
     * @param fillId          block synthesized below the TOP of generated columns where cubes were never generated
     * @param contentVersion  bump when block classes, fill id or face texture layers change (stored LODs with
     *                        another value are a mismatch)
     * @param cacheBytes      node data cache ({@code <= 0}: 256 MiB)
     * @param workerThreads   {@code <= 0}: 2
     * @param resetOnMismatch a mismatching store is wiped instead of failing creation
     */
    public record Config(int maxLevel, long minY, long maxY, int fillId, long contentVersion, long cacheBytes,
                         int workerThreads, boolean resetOnMismatch) {
        public static Config of(int maxLevel, int fillId) {
            return new Config(maxLevel, 0, 0, fillId, 0, 0, 0, false);
        }
    }

    private static final Cleaner CLEANER = Cleaner.create();

    private final CubeWorld world;
    private final Cleaner.Cleanable cleanable;
    private final Arena arena = Arena.ofShared();
    private final MemorySegment eventsOut;
    private final MemorySegment budgetSeg;
    private final LodEvents events = new LodEvents();
    private volatile MemorySegment lod;

    private CubeLod(CubeWorld world, CubeStore cubeStore, Path storeDir, Config config) {
        this.world = world;
        try (Arena a = Arena.ofConfined()) {
            MemorySegment desc = a.allocate(CendaVoxelWorld.LOD_DESC_BYTES, 8);
            cv_lod_desc.set_store_dir(desc, storeDir == null ? MemorySegment.NULL : a.allocateFrom(storeDir.toString()));
            cv_lod_desc.set_cube_store(desc, cubeStore == null ? MemorySegment.NULL : cubeStore.pointer());
            cv_lod_desc.set_min_y(desc, config.minY());
            cv_lod_desc.set_max_y(desc, config.maxY());
            cv_lod_desc.set_content_version(desc, config.contentVersion());
            cv_lod_desc.set_cache_bytes(desc, config.cacheBytes());
            cv_lod_desc.set_max_level(desc, config.maxLevel());
            cv_lod_desc.set_worker_threads(desc, config.workerThreads());
            cv_lod_desc.set_flags(desc, config.resetOnMismatch() ? 1 : 0);
            cv_lod_desc.set_fill_id(desc, (char) config.fillId());
            MemorySegment l = VoxelWorldAbi.cv_lod_create(world.pointer(), desc);
            if (l.equals(MemorySegment.NULL)) {
                throw new IllegalArgumentException("cv_lod_create failed: " + CendaVoxelWorld.lastError());
            }
            this.lod = l;
        } catch (Throwable t) {
            arena.close();
            throw t;
        }
        this.eventsOut = arena.allocate(ADDR);
        this.budgetSeg = arena.allocate(CendaVoxelWorld.LOD_BUDGET_BYTES, 8);
        this.cleanable = CLEANER.register(this, new Destroy(lod, world, cubeStore));
    }

    /**
     * An octree LOD over {@code world}.
     *
     * @param cubeStore the store unloaded cubes and columns are read from (the stream's), or null
     * @param storeDir  directory of the persisted nodes (one cv_store per level inside), or null: memory only.
     *                  Must not be the cube store's directory.
     */
    public static CubeLod create(CubeWorld world, CubeStore cubeStore, Path storeDir, Config config) {
        if (world == null || config == null) throw new IllegalArgumentException("world and config are required");
        return new CubeLod(world, cubeStore, storeDir, config);
    }

    private record Destroy(MemorySegment lod, CubeWorld world, CubeStore store) implements Runnable {
        @Override
        public void run() {
            try {
                VoxelWorldAbi.cv_lod_destroy(lod);
            } catch (Throwable ignored) {
                // releasing at exit
            }
        }
    }

    private MemorySegment pointer() {
        MemorySegment l = lod;
        if (l == null) throw new IllegalStateException("CubeLod is closed");
        return l;
    }

    public CubeWorld world() {
        return world;
    }

    /** Waits for running jobs, commits the level stores and frees the LOD. */
    @Override
    public void close() {
        if (lod != null) {
            lod = null;
            cleanable.clean();
            arena.close();
        }
    }

    /** Per-block classes ({@link #CLASS_AIR} ...) for ids {@code [0, classes.length)}; configuration, call first. */
    public void setBlockClasses(byte[] classes) {
        try (Arena a = Arena.ofConfined()) {
            MemorySegment seg = classes.length == 0 ? MemorySegment.NULL : a.allocateFrom(ValueLayout.JAVA_BYTE, classes);
            int r = VoxelWorldAbi.cv_lod_block_classes(pointer(), seg, classes.length);
            if (r < 0) throw failure("cv_lod_block_classes", r);
        }
    }

    /**
     * Where land nobody explored comes from ({@code cv_lod_source}).
     *
     * @param generator the {@code const cv_generator*} whose {@code lod_surface} is asked; it must outlive this LOD or the
     *                  next source. NULL: none, such land is handed back as FALLBACK
     * @param version   of everything it answers (seed, terrain rules): grids kept under another one are thrown away
     * @param carveLevel the coarsest level sampled with caves, -1 none
     * @param treeLevel the coarsest level sampled with trees, -1 none
     * @param threads   calls into the generator at a time ({@code <= 0}: all workers but one); they may block
     * @param keep      whether what it answered is kept in the store directory
     */
    public record Source(MemorySegment generator, long version, int carveLevel, int treeLevel, int threads, boolean keep) {
        public static final Source NONE = new Source(MemorySegment.NULL, 0, -1, -1, 0, false);
    }

    /** Any thread, any time: only levels the new source samples differently are asked for again. */
    public void setSource(Source source) {
        try (Arena a = Arena.ofConfined()) {
            MemorySegment s = a.allocate(CendaVoxelWorld.LOD_SOURCE_BYTES, 8);
            cv_lod_source.set_generator(s, source.generator());
            cv_lod_source.set_version(s, source.version());
            cv_lod_source.set_carve_level(s, source.carveLevel());
            cv_lod_source.set_tree_level(s, source.treeLevel());
            cv_lod_source.set_threads(s, source.threads());
            cv_lod_source.set_flags(s, source.keep() ? 1 : 0);
            int r = VoxelWorldAbi.cv_lod_set_source(pointer(), s);
            if (r < 0) throw failure("cv_lod_set_source", r);
        }
    }

    // ---- change feed ------------------------------------------------------------------------------------------

    /** OWNER THREAD, right after the stream's tick: its events (installs, changes, readiness) reach the LOD. */
    public void noteEvents(StreamEvents streamEvents) {
        if (streamEvents.count() == 0) return;
        int r = VoxelWorldAbi.cv_lod_note_events(pointer(), streamEvents.segment(), streamEvents.count());
        if (r < 0) throw failure("cv_lod_note_events", r);
    }

    /** Any thread: cubes (cx, cy, cz triples) whose content may have changed (hosts editing without a stream). */
    public void noteCubes(long... xyz) {
        if (xyz.length % 3 != 0) throw new IllegalArgumentException("triples expected");
        if (xyz.length == 0) return;
        try (Arena a = Arena.ofConfined()) {
            int r = VoxelWorldAbi.cv_lod_note_cubes(pointer(), a.allocateFrom(I64, xyz), (long) (xyz.length / 3));
            if (r < 0) throw failure("cv_lod_note_cubes", r);
        }
    }

    /** OWNER THREAD: column readiness without a stream (what COLUMN_READY / UNREADY do). */
    public void setColumnReady(long cx, long cz, boolean ready) {
        int r = VoxelWorldAbi.cv_lod_set_column_ready(pointer(), cx, cz, ready ? 1 : 0);
        if (r < 0) throw failure("cv_lod_set_column_ready", r);
    }

    // ---- view + tick -------------------------------------------------------------------------------------------

    /** Any thread: viewers as block-position triples (x, y, z ...) and the band policy; empty = draw nothing. */
    public void setView(long[] viewersXyz, LodPolicy policy) {
        if (viewersXyz.length % 3 != 0) throw new IllegalArgumentException("viewer triples expected");
        try (Arena a = Arena.ofConfined()) {
            int n = viewersXyz.length / 3;
            MemorySegment v = n == 0 ? MemorySegment.NULL : a.allocateFrom(I64, viewersXyz);
            MemorySegment p = a.allocate(LodPolicy.BYTES, 8);
            cv_lod_policy.set_blocks_per_cell(p, policy.blocksPerCell());
            cv_lod_policy.set_max_level(p, policy.maxLevel());
            cv_lod_policy.set_radius(p, policy.radius());
            cv_lod_policy.set_incomplete_depth(p, policy.incompleteDepth());
            cv_lod_policy.set_standby_from(p, policy.standbyFrom());
            cv_lod_policy.set_incomplete_min_level(p, policy.incompleteMinLevel());
            int r = VoxelWorldAbi.cv_lod_set_view(pointer(), v, n, p);
            if (r < 0) throw failure("cv_lod_set_view", r);
        }
    }

    /**
     * OWNER THREAD. Collects finished work, re-selects, schedules builds and returns this tick's events (the view
     * is reused, valid until the next tick).
     *
     * @param maxMeshBytes mesh bytes handed out for roots not touched by readiness changes; {@code <= 0}: unlimited
     */
    public LodEvents tick(long maxMeshBytes) {
        cv_lod_budget.set_max_mesh_bytes(budgetSeg, maxMeshBytes);
        int n = VoxelWorldAbi.cv_lod_tick(pointer(), budgetSeg, eventsOut);
        if (n < 0) throw failure("cv_lod_tick", n);
        events.reset(eventsOut.get(ADDR, 0), n);
        return events;
    }

    /** OWNER THREAD. The mesh of a SHOW / UPDATE event of the current tick. */
    public LodMesh mesh(int slot) {
        MemorySegment m = VoxelWorldAbi.cv_lod_mesh_get(pointer(), slot);
        if (m.equals(MemorySegment.NULL)) throw new IllegalArgumentException("no LOD mesh in slot " + slot + " this tick");
        return new LodMesh(m);
    }

    // ---- tools / tests -----------------------------------------------------------------------------------------

    /**
     * Any thread, blocking: a node's cells (32768 each, {@link CubeWorld#cellIndex} order; either array may be
     * null). Returns true when the node is complete.
     */
    public boolean readNode(int level, long nx, long ny, long nz, short[] ids, byte[] cells) {
        try (Arena a = Arena.ofConfined()) {
            MemorySegment idSeg = ids == null ? MemorySegment.NULL : a.allocate(ValueLayout.JAVA_SHORT, CendaVoxelWorld.CUBE_CELLS);
            MemorySegment cellSeg = cells == null ? MemorySegment.NULL : a.allocate(ValueLayout.JAVA_BYTE, CendaVoxelWorld.CUBE_CELLS);
            int r = VoxelWorldAbi.cv_lod_read_node(pointer(), level, nx, ny, nz, idSeg, cellSeg, MemorySegment.NULL);
            if (r < 0) throw failure("cv_lod_read_node", r);
            if (ids != null) MemorySegment.copy(idSeg, ValueLayout.JAVA_SHORT, 0, ids, 0, CendaVoxelWorld.CUBE_CELLS);
            if (cells != null) MemorySegment.copy(cellSeg, ValueLayout.JAVA_BYTE, 0, cells, 0, CendaVoxelWorld.CUBE_CELLS);
            return r == 1;
        }
    }

    /** Any thread, blocking: the node's content digest (builds it when needed). */
    public long nodeDigest(int level, long nx, long ny, long nz) {
        try (Arena a = Arena.ofConfined()) {
            MemorySegment d = a.allocate(I64);
            int r = VoxelWorldAbi.cv_lod_read_node(pointer(), level, nx, ny, nz, MemorySegment.NULL, MemorySegment.NULL, d);
            if (r < 0) throw failure("cv_lod_read_node", r);
            return d.get(I64, 0);
        }
    }

    /**
     * Any thread, blocking: meshes a node now. The returned view (and its segments) stays valid until the calling
     * thread's next {@code buildMesh}.
     */
    public LodMesh buildMesh(int level, long nx, long ny, long nz) {
        MemorySegment out = BUILD_OUT.get();
        int r = VoxelWorldAbi.cv_lod_build_mesh(pointer(), level, nx, ny, nz, out);
        if (r < 0) throw failure("cv_lod_build_mesh", r);
        return new LodMesh(out);
    }

    private static final ThreadLocal<MemorySegment> BUILD_OUT =
        ThreadLocal.withInitial(() -> Arena.ofAuto().allocate(CendaVoxelWorld.LOD_MESH_BYTES, 8));

    /** Any thread: blocks until no node is dirty and no job is queued or running. */
    public void waitIdle() {
        int r = VoxelWorldAbi.cv_lod_wait_idle(pointer());
        if (r < 0) throw failure("cv_lod_wait_idle", r);
    }

    /** Any thread: commits written node records (durable after this). */
    public void flush() {
        int r = VoxelWorldAbi.cv_lod_flush(pointer());
        if (r < 0) throw failure("cv_lod_flush", r);
    }

    public LodStats stats() {
        try (Arena a = Arena.ofConfined()) {
            MemorySegment s = a.allocate(CendaVoxelWorld.LOD_STATS_BYTES, 8);
            VoxelWorldAbi.cv_lod_stats_get(pointer(), s);
            return LodStats.read(s);
        }
    }

    /** The same as {@link CendaVoxelWorld#isAvailable}. */
    public static boolean isAvailable() {
        return CendaVoxelWorld.isAvailable();
    }
}
