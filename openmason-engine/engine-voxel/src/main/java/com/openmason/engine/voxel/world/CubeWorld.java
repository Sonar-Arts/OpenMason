package com.openmason.engine.voxel.world;

import com.openmason.engine.voxel.abi.VoxelWorldAbi;
import com.openmason.engine.voxel.abi.VoxelWorldAbi.cv_face_tex;
import com.openmason.engine.voxel.abi.VoxelWorldAbi.cv_fluid_desc;
import com.openmason.engine.voxel.abi.VoxelWorldAbi.cv_model_quad;
import com.openmason.engine.voxel.abi.VoxelWorldAbi.cv_shape_atom;
import com.openmason.engine.voxel.abi.VoxelWorldAbi.cv_shape_row;
import com.openmason.engine.voxel.abi.VoxelWorldAbi.cv_world_desc;

import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.ref.Cleaner;

import static com.openmason.engine.voxel.world.CendaVoxelWorld.ADDR;
import static com.openmason.engine.voxel.world.CendaVoxelWorld.COLUMN_CELLS;
import static com.openmason.engine.voxel.world.CendaVoxelWorld.CUBE_CELLS;
import static com.openmason.engine.voxel.world.CendaVoxelWorld.ERR_EXISTS;
import static com.openmason.engine.voxel.world.CendaVoxelWorld.ERR_MISSING;
import static com.openmason.engine.voxel.world.CendaVoxelWorld.I16;
import static com.openmason.engine.voxel.world.CendaVoxelWorld.I32;
import static com.openmason.engine.voxel.world.CendaVoxelWorld.I64;
import static com.openmason.engine.voxel.world.CendaVoxelWorld.failure;
import static com.openmason.engine.voxel.world.CendaVoxelWorld.isNeed;
import static com.openmason.engine.voxel.world.CendaVoxelWorld.needed;

/**
 * One native voxel world ({@code cv_world}, OpenMason #141): cubes of 32^3 blocks addressed by 64-bit
 * coordinates, paletted storage, per-cube masks, host layers and blobs, revisions and the dirty set, and
 * the surface tracker (#144). The behaviour lives in C++ ({@code cenda/native/kernels/src/voxel_world/},
 * contract {@code voxel_world.h}); this class only marshals.
 *
 * <p><b>Coordinates.</b> Block coordinates are {@code long} (x, y, z); cube coordinates are block
 * coordinates {@code >> 5}. Cell arrays of one cube are in {@link #cellIndex} order.
 *
 * <p><b>Results.</b> Reads of an unloaded cube answer {@link #MISSING} (or false/null), except cells known
 * to be air (at or above their column's TOP, see voxel_world.h "KNOWN AIR"). Bad arguments (writes outside
 * the vertical bounds, bad layers) throw {@link IllegalArgumentException}; corrupt bytes too.
 *
 * <p><b>Threads.</b> Every method may be called from any thread concurrently, except {@link #close()}, which
 * must not race other calls (close the world after its workers stopped). Buffers passed in are only used
 * during the call. {@link #meshCube} returns a per-thread object that the next call on the same thread
 * reuses.
 */
public final class CubeWorld implements AutoCloseable {

    private static final Logger LOGGER = LoggerFactory.getLogger(CubeWorld.class);

    /** {@link #get} and friends: the cube is not loaded and the cell is not known air. */
    public static final int MISSING = ERR_MISSING;
    /** {@link #uniformId}: the cube holds more than one block id. */
    public static final int NOT_UNIFORM = -1;

    public static final int CUBE_EDGE = VoxelWorldAbi.CV_CUBE_EDGE;
    public static final int CUBE_SHIFT = VoxelWorldAbi.CV_CUBE_SHIFT;
    public static final int MAX_LAYERS = VoxelWorldAbi.CV_MAX_LAYERS;
    public static final long UNBOUNDED_MIN = Long.MIN_VALUE;
    public static final long UNBOUNDED_MAX = Long.MAX_VALUE;

    /** Layer flags ({@code CV_LAYER_*}). */
    public static final int LAYER_SAVED = VoxelWorldAbi.CV_LAYER_SAVED;
    public static final int LAYER_NETWORK = VoxelWorldAbi.CV_LAYER_NETWORK;
    public static final int LAYER_MESHED = VoxelWorldAbi.CV_LAYER_MESHED;

    /** Encode parts ({@code CV_PART*}). */
    public static final int PART_BLOCKS = VoxelWorldAbi.CV_PART_BLOCKS;
    public static final int PART_BLOB = 0x80000000;
    public static final int PARTS_SAVED = 0xFFFFFFFF;
    public static final int PARTS_NETWORK = VoxelWorldAbi.CV_PARTS_NETWORK;

    public static int partLayer(int layer) {
        return 0x100 << layer;
    }

    /** Cell index of cube-local (lx, ly, lz), each 0..31 ({@code CV_CELL_INDEX}). */
    public static int cellIndex(int lx, int ly, int lz) {
        return (ly << 10) | (lz << 5) | lx;
    }

    private static final Cleaner CLEANER = Cleaner.create();

    private final long minY;
    private final long maxY;
    private final int airId;
    private final SurfaceSource source;
    /** Held so that a generator whose memory goes with this segment stays as long as the world and its stream. */
    @SuppressWarnings("unused")
    private final MemorySegment generator;
    private final Arena arena = Arena.ofAuto();   // the upcall stub; alive while this object is reachable
    private final Cleaner.Cleanable cleanable;
    private volatile MemorySegment world;
    private volatile boolean surfaceFailureLogged;

    private CubeWorld(long minY, long maxY, int airId, SurfaceSource source, MemorySegment generator) {
        this.minY = minY;
        this.maxY = maxY;
        this.airId = airId;
        this.source = source;
        this.generator = generator;
        MemorySegment desc = arena.allocate(CendaVoxelWorld.WORLD_DESC_BYTES, 8);
        cv_world_desc.set_min_y(desc, minY);
        cv_world_desc.set_max_y(desc, maxY);
        MemorySegment stub = source == null ? MemorySegment.NULL
            : VoxelWorldAbi.cv_surface_fn.pointer(this::surfaceUpcall, arena);
        cv_world_desc.set_surface(desc, stub);
        cv_world_desc.set_user(desc, MemorySegment.NULL);
        cv_world_desc.set_air_id(desc, (char) airId);
        cv_world_desc.set_reserved0(desc, (char) 0);
        cv_world_desc.set_reserved1(desc, 0);
        MemorySegment w = generator == null
            ? VoxelWorldAbi.cv_world_create(desc)
            : VoxelWorldAbi.cv_world_create_with_generator(desc, generator);
        if (w.equals(MemorySegment.NULL)) {
            throw new IllegalArgumentException("cv_world_create failed: " + CendaVoxelWorld.lastError());
        }
        this.world = w;
        // The cleaner action holds only the native pointer. The upcall stub lives in this object's arena: an
        // unreachable world receives no calls, so the stub is never used after it is freed.
        this.cleanable = CLEANER.register(this, new Destroy(world));
    }

    /**
     * Creates a native voxel world.
     *
     * @param minY    lowest block y (inclusive), or {@link #UNBOUNDED_MIN}
     * @param maxY    highest block y (exclusive), or {@link #UNBOUNDED_MAX}
     * @param airId   the empty block id
     * @param surface never-generated surface (may be null: never-generated space is open sky)
     * @throws IllegalStateException when the Cenda voxel world is unavailable (the message says why)
     */
    public static CubeWorld create(long minY, long maxY, int airId, SurfaceSource surface) {
        if (!CendaVoxelWorld.isAvailable()) {
            throw new IllegalStateException("Cenda voxel world unavailable: " + CendaVoxelWorld.unavailableReason());
        }
        if (minY >= maxY) throw new IllegalArgumentException("minY must be below maxY");
        if (airId < 0 || airId > 0xFFFF) throw new IllegalArgumentException("airId " + airId);
        return new CubeWorld(minY, maxY, airId, surface, null);
    }

    /**
     * Creates a native voxel world whose never-generated surface is a native generator's
     * {@code column_surface} ({@code cv_world_create_with_generator}): the world calls it directly on any thread,
     * with no Java upcall. This is the world a {@link CubeStream} over the same generator needs (known air, the
     * visibility walk and never-generated columns then agree with the generator). Java-implemented surfaces (e.g.
     * a profile computed in Java) use {@link #create} with a {@link SurfaceSource}.
     *
     * @param generator a native {@code cv_generator*} (the game lib's, or {@link CubeStream#createTestGenerator});
     *                  it must outlive the world
     * @throws IllegalStateException when the Cenda voxel world is unavailable (the message says why)
     * @throws IllegalArgumentException when the generator was built against another {@code CV_ABI_VERSION}
     */
    public static CubeWorld createForGenerator(long minY, long maxY, int airId, MemorySegment generator) {
        if (!CendaVoxelWorld.isAvailable()) {
            throw new IllegalStateException("Cenda voxel world unavailable: " + CendaVoxelWorld.unavailableReason());
        }
        if (minY >= maxY) throw new IllegalArgumentException("minY must be below maxY");
        if (airId < 0 || airId > 0xFFFF) throw new IllegalArgumentException("airId " + airId);
        if (generator == null || generator.equals(MemorySegment.NULL)) {
            throw new IllegalArgumentException("generator is required");
        }
        return new CubeWorld(minY, maxY, airId, null, generator);
    }

    private record Destroy(MemorySegment world) implements Runnable {
        @Override
        public void run() {
            try {
                VoxelWorldAbi.cv_world_destroy(world);
            } catch (Throwable ignored) {
                // the process is releasing the world
            }
        }
    }

    // Native code calls this on any thread. Must never throw.
    private int surfaceUpcall(MemorySegment user, long cx, long cz, MemorySegment skyOut, MemorySegment topOut) {
        try {
            long[][] buf = UPCALL_BUFFERS.get();
            long[] sky = buf[0];
            long[] top = buf[1];
            java.util.Arrays.fill(sky, Long.MIN_VALUE);
            java.util.Arrays.fill(top, Long.MIN_VALUE);
            if (!source.surface(cx, cz, sky, top)) return 0;
            long bytes = COLUMN_CELLS * 8L;
            MemorySegment.copy(sky, 0, skyOut.reinterpret(bytes), I64, 0, COLUMN_CELLS);
            MemorySegment.copy(top, 0, topOut.reinterpret(bytes), I64, 0, COLUMN_CELLS);
            return 1;
        } catch (Throwable t) {
            if (!surfaceFailureLogged) {
                surfaceFailureLogged = true;
                LOGGER.error("Surface source failed for column ({}, {}); treating it as unknown", cx, cz, t);
            }
            return 0;
        }
    }

    private static final ThreadLocal<long[][]> UPCALL_BUFFERS =
        ThreadLocal.withInitial(() -> new long[][] {new long[COLUMN_CELLS], new long[COLUMN_CELLS]});

    @Override
    public void close() {
        if (world != null) {
            world = null;
            cleanable.clean();
        }
    }

    /**
     * The native {@code cv_world}, for the engine's other native bindings (the streamer, the terrain pass): valid
     * until this world is closed.
     */
    public MemorySegment pointer() {
        MemorySegment w = world;
        if (w == null) throw new IllegalStateException("CubeWorld is closed");
        return w;
    }

    public long minY() {
        return minY;
    }

    public long maxY() {
        return maxY;
    }

    public int airId() {
        return airId;
    }

    // ---- per-thread native scratch ------------------------------------------------------------------------

    static final class Scratch {
        final MemorySegment small = Arena.ofAuto().allocate(64, 8);
        final MemorySegment cells = Arena.ofAuto().allocate(CUBE_CELLS * 2L, 8);
        final MemorySegment cells2 = Arena.ofAuto().allocate(CUBE_CELLS * 2L, 8);
        final MemorySegment column = Arena.ofAuto().allocate(COLUMN_CELLS * 8L, 8);
        private MemorySegment bytes = Arena.ofAuto().allocate(64 * 1024, 8);
        private MemorySegment longs = Arena.ofAuto().allocate(3 * 8 * 1024, 8);

        MemorySegment bytes(long n) {
            if (bytes.byteSize() < n) bytes = Arena.ofAuto().allocate(Math.max(n, bytes.byteSize() * 2), 8);
            return bytes;
        }

        MemorySegment longs(long n) {
            if (longs.byteSize() < n * 8) longs = Arena.ofAuto().allocate(Math.max(n * 8, longs.byteSize() * 2), 8);
            return longs;
        }
    }

    static final ThreadLocal<Scratch> SCRATCH = ThreadLocal.withInitial(Scratch::new);

    private static void checkCells(int length, String what) {
        if (length < CUBE_CELLS) throw new IllegalArgumentException(what + " needs " + CUBE_CELLS + " cells");
    }

    // ---- block table + layers -----------------------------------------------------------------------------

    /** Replaces the block table: {@code flags[id]} ({@link BlockFlags}) for ids {@code [0, flags.length)}. */
    public void setBlockTable(short[] flags) {
        if (flags.length > 65536) throw new IllegalArgumentException("more than 65536 block ids");
        try (Arena a = Arena.ofConfined()) {
            MemorySegment seg = a.allocate(Math.max(2L, flags.length * 2L), 8);
            MemorySegment.copy(flags, 0, seg, I16, 0, flags.length);
            int r = VoxelWorldAbi.cv_block_table_set(pointer(), seg, flags.length);
            if (r < 0) throw failure("cv_block_table_set", r);
        }
    }

    /** Declares what a host layer is ({@link #LAYER_SAVED}, {@link #LAYER_NETWORK}, {@link #LAYER_MESHED}). */
    public void defineLayer(int layer, int flags) {
        int r = VoxelWorldAbi.cv_layer_define(pointer(), layer, flags);
        if (r < 0) throw failure("cv_layer_define", r);
    }

    // ---- cubes --------------------------------------------------------------------------------------------

    /** Inserts a cube filled with one block; false when it already exists. */
    public boolean createCube(long cx, long cy, long cz, int fillId) {
        int r = VoxelWorldAbi.cv_cube_create(pointer(), cx, cy, cz, (char) fillId);
        if (r == ERR_EXISTS) return false;
        if (r < 0) throw failure("cv_cube_create", r);
        return true;
    }

    /** Removes a cube (its tracker contribution stays); false when it was not loaded. */
    public boolean removeCube(long cx, long cy, long cz) {
        int r = VoxelWorldAbi.cv_cube_remove(pointer(), cx, cy, cz);
        if (r == ERR_MISSING) return false;
        if (r < 0) throw failure("cv_cube_remove", r);
        return true;
    }

    public boolean hasCube(long cx, long cy, long cz) {
        return VoxelWorldAbi.cv_cube_exists(pointer(), cx, cy, cz) == 1;
    }

    public long cubeCount() {
        return VoxelWorldAbi.cv_cube_count(pointer());
    }

    /** Every loaded cube as triples (x0, y0, z0, x1, ...), unspecified order. */
    public long[] listCubes() {
        return triples(VoxelWorldAbi::cv_cube_list, "cv_cube_list");
    }

    /** Fills {@code out} with up to {@code cap} cubes; the count, or a {@code CV_NEED}. */
    @FunctionalInterface
    private interface CubeList {
        long read(MemorySegment world, MemorySegment out, long cap);
    }

    private long[] triples(CubeList list, String name) {
        Scratch s = SCRATCH.get();
        long cap = 1024;
        for (;;) {
            MemorySegment out = s.longs(3 * cap);
            long n = list.read(pointer(), out, cap);
            if (isNeed(n)) {
                cap = needed(n) + 64;
                continue;
            }
            if (n < 0) throw failure(name, n);
            long[] result = new long[(int) (3 * n)];
            MemorySegment.copy(out, I64, 0, result, 0, result.length);
            return result;
        }
    }

    /** Creates or replaces a whole cube from {@link #cellIndex}-ordered ids (layers reset, blob emptied). */
    public void writeIds(long cx, long cy, long cz, short[] ids) {
        checkCells(ids.length, "ids");
        MemorySegment seg = SCRATCH.get().cells;
        MemorySegment.copy(ids, 0, seg, I16, 0, CUBE_CELLS);
        writeIds(cx, cy, cz, seg);
    }

    /** As {@link #writeIds(long, long, long, short[])} from native memory (32768 uint16). */
    public void writeIds(long cx, long cy, long cz, MemorySegment ids) {
        int r = VoxelWorldAbi.cv_cube_write_ids(pointer(), cx, cy, cz, ids);
        if (r < 0) throw failure("cv_cube_write_ids", r);
    }

    /** Reads a cube's ids; false when it is not loaded. */
    public boolean readIds(long cx, long cy, long cz, short[] out) {
        checkCells(out.length, "out");
        MemorySegment seg = SCRATCH.get().cells;
        if (!readIds(cx, cy, cz, seg)) return false;
        MemorySegment.copy(seg, I16, 0, out, 0, CUBE_CELLS);
        return true;
    }

    public boolean readIds(long cx, long cy, long cz, MemorySegment out) {
        int r = VoxelWorldAbi.cv_cube_read_ids(pointer(), cx, cy, cz, out);
        if (r == ERR_MISSING) return false;
        if (r < 0) throw failure("cv_cube_read_ids", r);
        return true;
    }

    /** The cube's block id when every cell holds it, {@link #NOT_UNIFORM}, or {@link #MISSING}. */
    public int uniformId(long cx, long cy, long cz) {
        MemorySegment out = SCRATCH.get().small;
        int r = VoxelWorldAbi.cv_cube_uniform(pointer(), cx, cy, cz, out);
        if (r == ERR_MISSING) return MISSING;
        if (r < 0) throw failure("cv_cube_uniform", r);
        return r == 1 ? Short.toUnsignedInt(out.get(I16, 0)) : NOT_UNIFORM;
    }

    /** cv_cube_encode bytes of a cube ({@link #PARTS_SAVED}, {@link #PARTS_NETWORK} or a mask), null when missing. */
    public byte[] encode(long cx, long cy, long cz, int parts) {
        Scratch s = SCRATCH.get();
        long cap = 64 * 1024;
        for (;;) {
            MemorySegment out = s.bytes(cap);
            long n = VoxelWorldAbi.cv_cube_encode(pointer(), cx, cy, cz, parts, out, out.byteSize());
            if (isNeed(n)) {
                cap = needed(n);
                continue;
            }
            if (n == ERR_MISSING) return null;
            if (n < 0) throw failure("cv_cube_encode", n);
            return out.asSlice(0, n).toArray(java.lang.foreign.ValueLayout.JAVA_BYTE);
        }
    }

    /** Creates or replaces a cube from {@link #encode} bytes; corrupt bytes throw IllegalArgumentException. */
    public void decode(long cx, long cy, long cz, byte[] bytes) {
        MemorySegment seg = SCRATCH.get().bytes(Math.max(1, bytes.length));
        MemorySegment.copy(bytes, 0, seg, java.lang.foreign.ValueLayout.JAVA_BYTE, 0, bytes.length);
        decode(cx, cy, cz, seg, bytes.length);
    }

    public void decode(long cx, long cy, long cz, MemorySegment bytes, long length) {
        int r = VoxelWorldAbi.cv_cube_decode(pointer(), cx, cy, cz, bytes, length);
        if (r < 0) throw failure("cv_cube_decode", r);
    }

    // ---- blocks -------------------------------------------------------------------------------------------

    /** Block id, air outside the bounds or in known air, {@link #MISSING} for unknown cells. */
    public int get(long x, long y, long z) {
        int r = VoxelWorldAbi.cv_get(pointer(), x, y, z);
        if (r < 0 && r != MISSING) throw failure("cv_get", r);
        return r;
    }

    /** Writes a block; returns the previous id, or {@link #MISSING} when the cube is not loaded. */
    public int set(long x, long y, long z, int id) {
        int r = VoxelWorldAbi.cv_set(pointer(), x, y, z, (char) id);
        if (r < 0 && r != MISSING) throw failure("cv_set", r);
        return r;
    }

    /**
     * Reads the box [x0, x0+sx) x [y0, y0+sy) x [z0, z0+sz) into {@code out[((y-y0)*sz + (z-z0))*sx + (x-x0)]};
     * unknown cells of missing cubes get {@code missingId}. Returns the number of unknown cells.
     */
    public long readBox(long x0, long y0, long z0, int sx, int sy, int sz, short[] out, int missingId) {
        long n = (long) sx * sy * sz;
        if (sx <= 0 || sy <= 0 || sz <= 0 || out.length < n) throw new IllegalArgumentException("bad box");
        MemorySegment seg = SCRATCH.get().bytes(n * 2);
        long unknown = readBox(x0, y0, z0, sx, sy, sz, seg, missingId);
        MemorySegment.copy(seg, I16, 0, out, 0, (int) n);
        return unknown;
    }

    public long readBox(long x0, long y0, long z0, int sx, int sy, int sz, MemorySegment out, int missingId) {
        long r = VoxelWorldAbi.cv_read_box(pointer(), x0, y0, z0, sx, sy, sz, out, (char) missingId);
        if (r < 0) throw failure("cv_read_box", r);
        return r;
    }

    // ---- host layers ---------------------------------------------------------------------------------------

    /** Layer value, 0 outside the bounds, {@link #MISSING} when the cube is not loaded. */
    public int getLayer(int layer, long x, long y, long z) {
        int r = VoxelWorldAbi.cv_layer_get(pointer(), layer, x, y, z);
        if (r < 0 && r != MISSING) throw failure("cv_layer_get", r);
        return r;
    }

    /** Writes a layer value; returns the previous one or {@link #MISSING}. */
    public int setLayer(int layer, long x, long y, long z, int value) {
        int r = VoxelWorldAbi.cv_layer_set(pointer(), layer, x, y, z, (char) value);
        if (r < 0 && r != MISSING) throw failure("cv_layer_set", r);
        return r;
    }

    public boolean readLayer(int layer, long cx, long cy, long cz, short[] out) {
        checkCells(out.length, "out");
        MemorySegment seg = SCRATCH.get().cells;
        int r = VoxelWorldAbi.cv_layer_read_cube(pointer(), layer, cx, cy, cz, seg);
        if (r == ERR_MISSING) return false;
        if (r < 0) throw failure("cv_layer_read_cube", r);
        MemorySegment.copy(seg, I16, 0, out, 0, CUBE_CELLS);
        return true;
    }

    /** Replaces a whole layer of a cube; false when the cube is not loaded. */
    public boolean writeLayer(int layer, long cx, long cy, long cz, short[] values) {
        checkCells(values.length, "values");
        MemorySegment seg = SCRATCH.get().cells;
        MemorySegment.copy(values, 0, seg, I16, 0, CUBE_CELLS);
        int r = VoxelWorldAbi.cv_layer_write_cube(pointer(), layer, cx, cy, cz, seg);
        if (r == ERR_MISSING) return false;
        if (r < 0) throw failure("cv_layer_write_cube", r);
        return true;
    }

    /** The non-zero cells of a layer in one cube. */
    public record LayerCells(short[] index, short[] value, int count) {
    }

    /** Non-zero cells of a layer in one cube (cell indices + values), or null when the cube is not loaded. */
    public LayerCells scanLayer(int layer, long cx, long cy, long cz) {
        Scratch s = SCRATCH.get();
        MemorySegment idx = s.cells;
        MemorySegment val = s.cells2;
        long n = VoxelWorldAbi.cv_layer_scan(pointer(), layer, cx, cy, cz, idx, val, (long) CUBE_CELLS);
        if (n == ERR_MISSING) return null;
        if (n < 0) throw failure("cv_layer_scan", n);
        short[] i = new short[(int) n];
        short[] v = new short[(int) n];
        MemorySegment.copy(idx, I16, 0, i, 0, (int) n);
        MemorySegment.copy(val, I16, 0, v, 0, (int) n);
        return new LayerCells(i, v, (int) n);
    }

    // ---- blob ----------------------------------------------------------------------------------------------

    /** Sets the cube's host blob (empty array clears it); false when the cube is not loaded. */
    public boolean setBlob(long cx, long cy, long cz, byte[] data) {
        MemorySegment seg = SCRATCH.get().bytes(Math.max(1, data.length));
        MemorySegment.copy(data, 0, seg, java.lang.foreign.ValueLayout.JAVA_BYTE, 0, data.length);
        int r = VoxelWorldAbi.cv_cube_set_blob(pointer(), cx, cy, cz, seg, (long) data.length);
        if (r == ERR_MISSING) return false;
        if (r < 0) throw failure("cv_cube_set_blob", r);
        return true;
    }

    /** The cube's host blob (empty when none), or null when the cube is not loaded. */
    public byte[] getBlob(long cx, long cy, long cz) {
        Scratch s = SCRATCH.get();
        long cap = 4096;
        for (;;) {
            MemorySegment out = s.bytes(cap);
            long n = VoxelWorldAbi.cv_cube_get_blob(pointer(), cx, cy, cz, out, out.byteSize());
            if (isNeed(n)) {
                cap = needed(n);
                continue;
            }
            if (n == ERR_MISSING) return null;
            if (n < 0) throw failure("cv_cube_get_blob", n);
            return out.asSlice(0, n).toArray(java.lang.foreign.ValueLayout.JAVA_BYTE);
        }
    }

    // ---- revisions + dirty set -----------------------------------------------------------------------------

    public long worldRevision() {
        return VoxelWorldAbi.cv_world_revision(pointer());
    }

    /** The cube's revision, 0 when it is not loaded. */
    public long cubeRevision(long cx, long cy, long cz) {
        return VoxelWorldAbi.cv_cube_revision(pointer(), cx, cy, cz);
    }

    /** Takes every cube that needs re-meshing, as triples (x0, y0, z0, x1, ...). */
    public long[] drainDirty() {
        return triples(VoxelWorldAbi::cv_drain_dirty, "cv_drain_dirty");
    }

    // ---- surface tracker (#144) ----------------------------------------------------------------------------

    /** First free y above the topmost sky-opaque block at (x, z); {@link #minY()} when nothing is known. */
    public long surfaceY(long x, long z) {
        return columnValue(VoxelWorldAbi::cv_surface_y, "cv_surface_y", x, z);
    }

    /** First free y above the topmost non-air block at (x, z); {@link #minY()} when nothing is known. */
    public long topY(long x, long z) {
        return columnValue(VoxelWorldAbi::cv_top_y, "cv_top_y", x, z);
    }

    @FunctionalInterface
    private interface ColumnValue {
        int read(MemorySegment world, long x, long z, MemorySegment out);
    }

    private long columnValue(ColumnValue value, String name, long x, long z) {
        MemorySegment out = SCRATCH.get().small;
        int r = value.read(pointer(), x, z, out);
        if (r < 0 && r != ERR_MISSING) throw failure(name, r);
        return out.get(I64, 0);
    }

    /** The 32x32 SKY surface of column (cx, cz) at {@code out[lz * 32 + lx]}; false when nothing is known. */
    public boolean surfaceColumn(long cx, long cz, long[] out) {
        if (out.length < COLUMN_CELLS) throw new IllegalArgumentException("out needs 1024 entries");
        MemorySegment seg = SCRATCH.get().column;
        int r = VoxelWorldAbi.cv_surface_column(pointer(), cx, cz, seg);
        if (r < 0 && r != ERR_MISSING) throw failure("cv_surface_column", r);
        MemorySegment.copy(seg, I64, 0, out, 0, COLUMN_CELLS);
        return r == 0;
    }

    /** {@link #topRange}: min/max TOP and min SKY over a column's 32x32 cells. */
    public record TopRange(long topMin, long topMax, long skyMin, boolean known) {
    }

    public TopRange topRange(long cx, long cz) {
        MemorySegment out = SCRATCH.get().small;
        int r = VoxelWorldAbi.cv_top_range(pointer(), cx, cz, out, out.asSlice(8), out.asSlice(16));
        if (r < 0 && r != ERR_MISSING) throw failure("cv_top_range", r);
        return new TopRange(out.get(I64, 0), out.get(I64, 8), out.get(I64, 16), r == 0);
    }

    /** The column record (tracker + generated runs), or null when the world has no such column. */
    public byte[] encodeColumn(long cx, long cz) {
        Scratch s = SCRATCH.get();
        long cap = 16 * 1024;
        for (;;) {
            MemorySegment out = s.bytes(cap);
            long n = VoxelWorldAbi.cv_column_encode(pointer(), cx, cz, out, out.byteSize());
            if (isNeed(n)) {
                cap = needed(n);
                continue;
            }
            if (n == ERR_MISSING) return null;
            if (n < 0) throw failure("cv_column_encode", n);
            return out.asSlice(0, n).toArray(java.lang.foreign.ValueLayout.JAVA_BYTE);
        }
    }

    /** Creates or replaces a column from {@link #encodeColumn} bytes (corrupt bytes throw). */
    public void decodeColumn(long cx, long cz, byte[] bytes) {
        MemorySegment seg = SCRATCH.get().bytes(Math.max(1, bytes.length));
        MemorySegment.copy(bytes, 0, seg, java.lang.foreign.ValueLayout.JAVA_BYTE, 0, bytes.length);
        int r = VoxelWorldAbi.cv_column_decode(pointer(), cx, cz, seg, (long) bytes.length);
        if (r < 0) throw failure("cv_column_decode", r);
    }

    /** Forgets a column (after encoding it). False when it still has loaded cubes or does not exist. */
    public boolean removeColumn(long cx, long cz) {
        int r = VoxelWorldAbi.cv_column_remove(pointer(), cx, cz);
        if (r == ERR_EXISTS || r == ERR_MISSING) return false;
        if (r < 0) throw failure("cv_column_remove", r);
        return true;
    }

    // ---- mesher + visibility (#143) -------------------------------------------------------------------------

    /**
     * Meshes a cube ({@code CV_MESH_*} flags) into this thread's reusable {@link CubeMesh} (grown and
     * retried on {@code CV_NEED}); null when the cube is not loaded. The result is valid until the next
     * meshCube on the same thread.
     */
    public CubeMesh meshCube(long cx, long cy, long cz, int flags) {
        return CubeMesh.forThread().mesh(pointer(), cx, cy, cz, flags) ? CubeMesh.forThread() : null;
    }

    /** The cube's 15 face-pair visibility bits, or {@link #MISSING}. */
    public int cubeVisibility(long cx, long cy, long cz) {
        int r = VoxelWorldAbi.cv_cube_visibility(pointer(), cx, cy, cz);
        if (r < 0 && r != MISSING) throw failure("cv_cube_visibility", r);
        return r;
    }

    // ---- host models, fluids, face textures (native host geometry, #143) ---------------------------------------

    /** {@link ModelQuad#flags}: alpha-blended (translucent pass). */
    public static final int MODEL_TRANSLUCENT = 1;
    /** {@link ModelQuad#flags}: alpha-tested (cutout). */
    public static final int MODEL_CUTOUT = 2;
    /** {@link ModelQuad#flags}: no ambient occlusion (sky light only). */
    public static final int MODEL_NO_AO = 4;
    /** {@link ModelQuad#cullFace}: never culled (crosses, interior geometry). */
    public static final int CULL_NEVER = 6;
    private static final long MODEL_QUAD_BYTES = cv_model_quad.BYTES;
    /** Lowest cell-local model corner coordinate {@link #defineModel} accepts ({@code CV_MODEL_CORNER_MIN}). */
    public static final float MODEL_CORNER_MIN = VoxelWorldAbi.CV_MODEL_CORNER_MIN;
    /** Highest cell-local model corner coordinate {@link #defineModel} accepts ({@code CV_MODEL_CORNER_MAX}). */
    public static final float MODEL_CORNER_MAX = VoxelWorldAbi.CV_MODEL_CORNER_MAX;

    /**
     * One quad of a host model ({@code cv_model_quad}): four cell-local corners {@code pos[corner * 3 + axis]}
     * in [{@link #MODEL_CORNER_MIN}, {@link #MODEL_CORNER_MAX}] (usually [0, 1]; a model may reach 4 cells past
     * its anchor), their UVs {@code uv[corner * 2 + c]}, the normal, the texture-array layer, the face (0..5,
     * cv_quad order) whose covering neighbour hides it or {@link #CULL_NEVER}, and {@code MODEL_*} flags. Drawn
     * as triangles (0,1,2) (0,2,3). A quad with a corner outside [-1, 2] is never culled (one neighbour cell
     * cannot hide it) and neighbour face rules skip it; see {@code cv_model_quad} in voxel_world.h.
     */
    public record ModelQuad(float[] pos, float[] uv, float[] normal, int textureLayer, int cullFace, int flags) {
        public ModelQuad {
            if (pos.length != 12 || uv.length != 8 || normal.length != 3) {
                throw new IllegalArgumentException("ModelQuad needs 12 position, 8 uv and 3 normal floats");
            }
        }
    }

    /** Defines (or replaces) host model {@code modelId} (0..65535). */
    public void defineModel(int modelId, java.util.List<ModelQuad> quads) {
        try (Arena a = Arena.ofConfined()) {
            MemorySegment seg = a.allocate(Math.max(1, quads.size()) * MODEL_QUAD_BYTES, 8);
            for (int i = 0; i < quads.size(); i++) {
                ModelQuad q = quads.get(i);
                long base = i * MODEL_QUAD_BYTES;
                MemorySegment.copy(q.pos(), 0, seg, java.lang.foreign.ValueLayout.JAVA_FLOAT, base, 12);
                MemorySegment.copy(q.uv(), 0, seg, java.lang.foreign.ValueLayout.JAVA_FLOAT, base + 48, 8);
                MemorySegment.copy(q.normal(), 0, seg, java.lang.foreign.ValueLayout.JAVA_FLOAT, base + 80, 3);
                cv_model_quad.set_texture_layer(seg, base, (char) q.textureLayer());
                cv_model_quad.set_cull_face(seg, base, (byte) q.cullFace());
                cv_model_quad.set_flags(seg, base, (byte) q.flags());
            }
            int r = VoxelWorldAbi.cv_model_define(pointer(), modelId, seg, quads.size());
            if (r < 0) throw failure("cv_model_define", r);
        }
    }

    /**
     * Binds {@code (blockId, stateValue of layer stateLayer)} to a model; {@code stateLayer < 0} binds every
     * state of the block; {@code modelId < 0} removes the binding.
     */
    public void bindBlockModel(int blockId, int stateLayer, int stateValue, int modelId) {
        int r = VoxelWorldAbi.cv_block_model_bind(pointer(), (char) blockId, stateLayer, (char) stateValue, modelId);
        if (r < 0) throw failure("cv_block_model_bind", r);
    }

    /**
     * Meshes cells of block {@code fluidId} as fluid (WATERQUAD16) from host layer {@code layer}: value =
     * level(0..7) | falling << 3 | source << 4 | (river flow octant + 1) << 5, 0 = source.
     * {@code surfaceByLevel} = 8 surface heights in the cell; [0] is used for sources and falling cells.
     */
    public void setFluid(int layer, int fluidId, float[] surfaceByLevel) {
        if (surfaceByLevel.length != 8) throw new IllegalArgumentException("surfaceByLevel needs 8 floats");
        fluidDesc(layer, fluidId, surfaceByLevel);
    }

    /** Stops meshing {@code fluidId} as a fluid. */
    public void removeFluid(int fluidId) {
        fluidDesc(-1, fluidId, new float[8]);
    }

    private void fluidDesc(int layer, int fluidId, float[] surface) {
        try (Arena a = Arena.ofConfined()) {
            MemorySegment d = a.allocate(40, 8);
            cv_fluid_desc.set_layer(d, layer);
            cv_fluid_desc.set_fluid_id(d, (char) fluidId);
            MemorySegment.copy(surface, 0, d, java.lang.foreign.ValueLayout.JAVA_FLOAT, 8, 8);
            int r = VoxelWorldAbi.cv_fluid_set(pointer(), d);
            if (r < 0) throw failure("cv_fluid_set", r);
        }
    }

    /** One cube face's texture for the GPU packer ({@code cv_face_tex}): array layer, UV orientation 0..7. */
    public record FaceTexture(int layer, int orientation, boolean alphaTest) {
    }

    /** Sets the six face textures (cv_quad face order) the packer writes into QUAD16 records of {@code blockId}. */
    public void setBlockFaces(int blockId, FaceTexture[] faces) {
        if (faces.length != 6) throw new IllegalArgumentException("six faces expected");
        try (Arena a = Arena.ofConfined()) {
            MemorySegment seg = a.allocate(24, 8);
            for (int f = 0; f < 6; f++) {
                cv_face_tex.set_layer(seg, f * cv_face_tex.BYTES, (char) faces[f].layer());
                cv_face_tex.set_orientation(seg, f * cv_face_tex.BYTES, (byte) faces[f].orientation());
                cv_face_tex.set_flags(seg, f * cv_face_tex.BYTES, (byte) (faces[f].alphaTest() ? 1 : 0));
            }
            int r = VoxelWorldAbi.cv_block_faces_set(pointer(), (char) blockId, seg);
            if (r < 0) throw failure("cv_block_faces_set", r);
        }
    }

    /** {@link #addFaceRule} kind: drop the face when the neighbour across it is one of the ids. */
    public static final int FACE_RULE_CULL_WHEN_NEIGHBOUR_IN = VoxelWorldAbi.CV_FACE_RULE_CULL_WHEN_NEIGHBOUR_IN;
    /** {@link #addFaceRule} kind: draw the face opaque (alpha test + blending off) when the neighbour is one of the ids. */
    public static final int FACE_RULE_OPAQUE_WHEN_NEIGHBOUR_IN = VoxelWorldAbi.CV_FACE_RULE_OPAQUE_WHEN_NEIGHBOUR_IN;
    /** {@link #addFaceRule} face mask: all six faces. */
    public static final int ALL_FACES = 0x3F;

    /** {@link #addFaceRule} face mask bit of a cv_quad face (0 top, 1 bottom, 2 north, 3 south, 4 east, 5 west). */
    public static int faceBit(int face) {
        return 1 << face;
    }

    /**
     * Adds a neighbour face rule (voxel_world.h {@code cv_face_rule_add}): faces in {@code faceMask} of
     * {@code blockId} cells (every state when {@code stateLayer < 0}, else only cells whose layer holds
     * {@code stateValue}) whose neighbour across the face is one of {@code neighbourIds} are culled
     * ({@link #FACE_RULE_CULL_WHEN_NEIGHBOUR_IN}) or drawn opaque ({@link #FACE_RULE_OPAQUE_WHEN_NEIGHBOUR_IN}).
     * Applies to cube faces, model quads with a cull face and (cull only) fluid faces.
     */
    public void addFaceRule(int blockId, int stateLayer, int stateValue, int faceMask, int kind, int... neighbourIds) {
        if (neighbourIds.length == 0) throw new IllegalArgumentException("at least one neighbour id");
        try (Arena a = Arena.ofConfined()) {
            MemorySegment ids = a.allocate(2L * neighbourIds.length, 2);
            for (int i = 0; i < neighbourIds.length; i++) {
                ids.set(java.lang.foreign.ValueLayout.JAVA_SHORT, 2L * i, (short) neighbourIds[i]);
            }
            int r = VoxelWorldAbi.cv_face_rule_add(pointer(), (char) blockId, stateLayer, (char) stateValue, (byte) faceMask,
                kind, ids, neighbourIds.length);
            if (r < 0) throw failure("cv_face_rule_add", r);
        }
    }

    /** Removes every face rule of {@code blockId}, or of every block when {@code blockId < 0}. */
    public void clearFaceRules(int blockId) {
        int r = VoxelWorldAbi.cv_face_rules_clear(pointer(), blockId);
        if (r < 0) throw failure("cv_face_rules_clear", r);
    }

    // ---- neighbour shapes (cv_shape_define / cv_block_shape_bind, 2026-12-03) -------------------------------

    /** {@link ShapeAtom#test}: the neighbour is a cube block ({@code CV_BLOCK_CUBE}). */
    public static final int SHAPE_TEST_CUBE = VoxelWorldAbi.CV_SHAPE_TEST_CUBE;
    /** {@link ShapeAtom#test}: the neighbour holds the cell's own block id. */
    public static final int SHAPE_TEST_SAME = VoxelWorldAbi.CV_SHAPE_TEST_SAME;
    /** {@link ShapeAtom#test}: the neighbour id is one of {@link ShapeAtom#ids}. */
    public static final int SHAPE_TEST_IDS = VoxelWorldAbi.CV_SHAPE_TEST_IDS;
    /** Most atoms one shape may test ({@code CV_SHAPE_MAX_ATOMS}): 4096 masks. */
    public static final int SHAPE_MAX_ATOMS = VoxelWorldAbi.CV_SHAPE_MAX_ATOMS;
    /** Highest shape id ({@code CV_SHAPE_MAX_ID}). */
    public static final int SHAPE_MAX_ID = VoxelWorldAbi.CV_SHAPE_MAX_ID;

    /**
     * One neighbour test of a shape ({@code cv_shape_atom}): offset {@code (dx, dy, dz)} in -1..1 (not all 0) in the
     * shape's own frame and a {@code SHAPE_TEST_*}; {@code ids} only for {@link #SHAPE_TEST_IDS} (empty otherwise).
     */
    public record ShapeAtom(int dx, int dy, int dz, int test, int[] ids) {
        public ShapeAtom {
            ids = ids == null ? new int[0] : ids.clone();
        }
    }

    /** One row of a shape ({@code cv_shape_row}): draw {@code modelId} when {@code (mask & care) == want}. */
    public record ShapeRow(int modelId, int care, int want) {
    }

    /**
     * Defines (or replaces) neighbour shape {@code shapeId} (voxel_world.h {@code cv_shape_define}): every mask over
     * {@code atoms} draws the distinct models of the rows that hold, merged; for a cube block, a mask drawing exactly
     * {@code cubeModel} (-1: none) stays the plain cube. The rows' models must be defined already.
     */
    public void defineShape(int shapeId, java.util.List<ShapeAtom> atoms, java.util.List<ShapeRow> rows, int cubeModel) {
        int idCount = 0;
        for (ShapeAtom atom : atoms) idCount += atom.ids().length;
        try (Arena a = Arena.ofConfined()) {
            MemorySegment at = a.allocate(Math.max(1, atoms.size()) * 8L, 8);
            MemorySegment ids = a.allocate(Math.max(1, idCount) * 2L, 2);
            int next = 0;
            for (int i = 0; i < atoms.size(); i++) {
                ShapeAtom atom = atoms.get(i);
                long base = i * cv_shape_atom.BYTES;
                cv_shape_atom.set_dx(at, base, (byte) atom.dx());
                cv_shape_atom.set_dy(at, base, (byte) atom.dy());
                cv_shape_atom.set_dz(at, base, (byte) atom.dz());
                cv_shape_atom.set_test(at, base, (byte) atom.test());
                cv_shape_atom.set_id_count(at, base, atom.ids().length);
                for (int id : atom.ids()) {
                    ids.set(java.lang.foreign.ValueLayout.JAVA_SHORT, 2L * next++, (short) id);
                }
            }
            MemorySegment rs = a.allocate(Math.max(1, rows.size()) * 12L, 4);
            for (int i = 0; i < rows.size(); i++) {
                ShapeRow row = rows.get(i);
                cv_shape_row.set_model_id(rs, i * cv_shape_row.BYTES, row.modelId());
                cv_shape_row.set_care(rs, i * cv_shape_row.BYTES, row.care());
                cv_shape_row.set_want(rs, i * cv_shape_row.BYTES, row.want());
            }
            int r = VoxelWorldAbi.cv_shape_define(pointer(), shapeId, at, atoms.size(), ids, idCount, rs, rows.size(), cubeModel);
            if (r < 0) throw failure("cv_shape_define", r);
        }
    }

    /**
     * Binds {@code (blockId, stateValue of layer stateLayer)} to shape {@code shapeId} turned {@code quarterTurns}
     * (0..3, one turn takes south to east); {@code stateLayer < 0} sets the block's fallback for every state;
     * {@code shapeId < 0} removes the entry ({@code cv_block_shape_bind}).
     */
    public void bindBlockShape(int blockId, int stateLayer, int stateValue, int shapeId, int quarterTurns) {
        int r = VoxelWorldAbi.cv_block_shape_bind(pointer(), (char) blockId, stateLayer, (char) stateValue, shapeId,
            quarterTurns);
        if (r < 0) throw failure("cv_block_shape_bind", r);
    }

    /** Removes every shape binding of {@code blockId}, or of every block when {@code blockId < 0}. */
    public void clearBlockShapes(int blockId) {
        int r = VoxelWorldAbi.cv_block_shapes_clear(pointer(), blockId);
        if (r < 0) throw failure("cv_block_shapes_clear", r);
    }

    /**
     * The shape a cell draws in a near (detail) mesh ({@code cv_shape_cell}): {@code drawsModel} false when it has no
     * shape ({@code shapeId} -1) or draws as its plain cube.
     */
    public record ShapeCell(boolean drawsModel, int shapeId, int quarterTurns, int mask) {
    }

    /** {@code cv_shape_cell} of block {@code (x, y, z)}, read from the world now. */
    public ShapeCell shapeCell(long x, long y, long z) {
        try (Arena a = Arena.ofConfined()) {
            MemorySegment out = a.allocate(12, 4);
            int r = VoxelWorldAbi.cv_shape_cell(pointer(), x, y, z, out, out.asSlice(4), out.asSlice(8));
            if (r < 0) throw failure("cv_shape_cell", r);
            return new ShapeCell(r == 1, out.get(I32, 0), out.get(I32, 4), out.get(I32, 8));
        }
    }

    /** The composed model of {@code (shapeId, quarterTurns, mask)}, cell-local ({@code cv_shape_quads}). */
    public java.util.List<ModelQuad> shapeQuads(int shapeId, int quarterTurns, int mask) {
        int cap = 64;
        try (Arena a = Arena.ofConfined()) {
            for (int attempt = 0; attempt < 2; attempt++) {
                MemorySegment seg = a.allocate(cap * MODEL_QUAD_BYTES, 8);
                int r = VoxelWorldAbi.cv_shape_quads(pointer(), shapeId, quarterTurns, mask, seg, cap);
                if (isNeed(r)) {
                    cap = (int) needed(r);
                    continue;
                }
                if (r < 0) throw failure("cv_shape_quads", r);
                java.util.List<ModelQuad> out = new java.util.ArrayList<>(r);
                for (int i = 0; i < r; i++) {
                    long base = i * MODEL_QUAD_BYTES;
                    float[] pos = new float[12];
                    float[] uv = new float[8];
                    float[] normal = new float[3];
                    MemorySegment.copy(seg, java.lang.foreign.ValueLayout.JAVA_FLOAT, base, pos, 0, 12);
                    MemorySegment.copy(seg, java.lang.foreign.ValueLayout.JAVA_FLOAT, base + 48, uv, 0, 8);
                    MemorySegment.copy(seg, java.lang.foreign.ValueLayout.JAVA_FLOAT, base + 80, normal, 0, 3);
                    out.add(new ModelQuad(pos, uv, normal,
                        Short.toUnsignedInt((short) cv_model_quad.get_texture_layer(seg, base)),
                        Byte.toUnsignedInt(cv_model_quad.get_cull_face(seg, base)),
                        Byte.toUnsignedInt(cv_model_quad.get_flags(seg, base))));
                }
                return out;
            }
            throw new IllegalStateException("cv_shape_quads: model kept growing");
        }
    }

    /** {@link #visibleCubes}: visible present cubes and unknown missing ones, both as triples. */
    public record VisibleCubes(long[] visible, long[] missing, long missingTotal) {
    }

    /**
     * Visibility-graph walk from the camera cube (voxel_world.h {@code cv_visible_cubes}); {@code planes}
     * is null or 24 floats (6 planes a,b,c,d in camera-cube-relative block coordinates). Allocates its
     * result arrays on every call; per-frame callers use
     * {@link #visibleCubes(long, long, long, int, float[], VisibleCubeBuffers)}. {@code missing} holds at
     * most {@code missingCap} cubes, {@code missingTotal} counts all of them.
     */
    public VisibleCubes visibleCubes(long camCx, long camCy, long camCz, int maxRadius, float[] planes, int missingCap) {
        Scratch s = SCRATCH.get();
        try (Arena a = Arena.ofConfined()) {
            MemorySegment planeSeg = MemorySegment.NULL;
            if (planes != null) {
                if (planes.length < 24) throw new IllegalArgumentException("planes needs 24 floats");
                planeSeg = a.allocate(24 * 4L, 8);
                MemorySegment.copy(planes, 0, planeSeg, java.lang.foreign.ValueLayout.JAVA_FLOAT, 0, 24);
            }
            MemorySegment missingCount = a.allocate(8, 8);
            long cap = 4096;
            long missCap = Math.max(1, missingCap);
            MemorySegment missing = a.allocate(3 * missCap * 8, 8);
            for (;;) {
                MemorySegment out = s.longs(3 * cap);
                long n = VoxelWorldAbi.cv_visible_cubes(pointer(), camCx, camCy, camCz, maxRadius, planeSeg, out, cap,
                    missing, missCap, missingCount);
                if (isNeed(n)) {
                    // The native call reports "needed" for whichever list overflowed and never truncates:
                    // grow the one that did (the missing list too - the old loop grew only the visible one
                    // and spun forever once more than missingCap cubes were missing).
                    long total = missingCount.get(I64, 0);
                    if (total > missCap) {
                        missCap = total + 64;
                        missing = a.allocate(3 * missCap * 8, 8);
                    } else {
                        cap = needed(n) + 64;
                    }
                    continue;
                }
                if (n < 0) throw failure("cv_visible_cubes", n);
                long[] visible = new long[(int) (3 * n)];
                MemorySegment.copy(out, I64, 0, visible, 0, visible.length);
                long total = missingCount.get(I64, 0);
                long[] miss = new long[(int) (3 * Math.min(total, Math.max(0, missingCap)))];
                MemorySegment.copy(missing, I64, 0, miss, 0, miss.length);
                return new VisibleCubes(visible, miss, total);
            }
        }
    }

    /**
     * {@link #visibleCubes(long, long, long, int, float[], int)} into caller-owned, reusable buffers — no
     * allocation per call once {@code out} has grown to the walk's size (it grows itself when the native
     * call reports an overflow, then the walk is retried). {@code planes} (null or 24 floats) is copied
     * into {@code out}'s native plane block. Returns the visible count; {@code out} holds both lists.
     */
    public int visibleCubes(long camCx, long camCy, long camCz, int maxRadius, float[] planes,
                            VisibleCubeBuffers out) {
        MemorySegment planeSeg = out.planes(planes);
        for (;;) {
            long n = visibleCubesInto(camCx, camCy, camCz, maxRadius, planeSeg, out.visible(),
                out.missing(), out.missingCountOut());
            long missing = out.missingCountOut().get(I64, 0);
            if (n < 0) {
                out.ensure(missing > out.missingCapacity() ? 0 : -n, missing);
                continue;
            }
            out.set((int) n, (int) missing);
            return (int) n;
        }
    }

    /**
     * The raw walk into caller memory ({@code cv_visible_cubes} as is): {@code planes} = 24 native floats
     * or {@link MemorySegment#NULL}; {@code outXyz} / {@code outMissing} hold {@code byteSize / 24} triples
     * each ({@code outMissing} may be NULL to skip the list); {@code outMissingCount} (8 bytes, or NULL)
     * receives the missing count. Returns the visible count, or {@code -needed} (negative) when a list was
     * too small: the visible list when {@code needed} visible cubes did not fit, else the missing list
     * (compare the reported missing count with its capacity). Nothing is written on overflow.
     */
    public long visibleCubesInto(long camCx, long camCy, long camCz, int maxRadius, MemorySegment planes,
                                 MemorySegment outXyz, MemorySegment outMissing, MemorySegment outMissingCount) {
        long cap = outXyz.byteSize() / 24;
        long missingCap = outMissing.equals(MemorySegment.NULL) ? 0 : outMissing.byteSize() / 24;
        long n = VoxelWorldAbi.cv_visible_cubes(pointer(), camCx, camCy, camCz, maxRadius, planes, outXyz, cap,
            outMissing, missingCap, outMissingCount);
        if (isNeed(n)) return -needed(n);
        if (n < 0) throw failure("cv_visible_cubes", n);
        return n;
    }
}
