package com.openmason.engine.atmosphere;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;
import java.nio.ByteOrder;
import java.nio.FloatBuffer;

/**
 * Where the ground fog lies ({@code matm_fog_map}, {@code mason/atmosphere.h}, OpenMason #187): a window of an endless
 * grid of square cells, kept round the eye. Each cell has a coverage (0 = no fog .. 1) and the world height of its
 * ground. Moving the window asks the host only for the cells it has not had before.
 *
 * <p>The fog thins out round the eye and is gone {@link #REACH} of the window's side away, so keep the eye within
 * {@link #slack()} blocks of the window's centre. Host memory, no GL: {@link MasonAtmosphere.Fog#update(FogFrame,
 * FogMap)} keeps the texture. One thread at a time.
 */
public final class FogMap implements AutoCloseable {

    /** {@code MATM_FOG_MAP_REACH}. */
    public static final float REACH = 15f / 32f;

    private static final int MAX_FILLS = 2;
    private static final long FILL_BYTES = 32;

    /** Cells to write, {@code width * height} of them from ({@code x}, {@code z}) on, x fastest. */
    public static final class Cells {
        private final long x;
        private final long z;
        private final int width;
        private final int height;
        private final FloatBuffer data;

        private Cells(MemorySegment fill) {
            x = fill.get(ValueLayout.JAVA_LONG, 0);
            z = fill.get(ValueLayout.JAVA_LONG, 8);
            width = fill.get(ValueLayout.JAVA_INT, 16);
            height = fill.get(ValueLayout.JAVA_INT, 20);
            data = fill.get(ValueLayout.ADDRESS, 24).reinterpret(8L * width * height).asByteBuffer()
                .order(ByteOrder.nativeOrder()).asFloatBuffer();
        }

        public long x() {
            return x;
        }

        public long z() {
            return z;
        }

        public int width() {
            return width;
        }

        public int height() {
            return height;
        }

        /** Writes the next cell. The ground matters where the cell or one of its eight neighbours has coverage. */
        public void put(float coverage, float ground) {
            data.put(coverage).put(ground);
        }
    }

    @FunctionalInterface
    public interface Fill {
        /** Puts every cell of {@code cells}, row by row; one that is not put has no fog. */
        void fill(Cells cells);
    }

    private final int cells;
    private final float cellSize;
    private final Arena arena = Arena.ofShared();
    private final MemorySegment fills = arena.allocate(MAX_FILLS * FILL_BYTES, 8);
    private MemorySegment map;

    /**
     * A window of {@code cells}^2 cells of {@code cellSize} blocks, empty until its first {@link #move}.
     *
     * @throws IllegalArgumentException for a size outside 4 .. 1024 cells or a cell size that is not positive
     */
    public FogMap(int cells, float cellSize) {
        MasonAtmosphere.requireAvailable();
        this.cells = cells;
        this.cellSize = cellSize;
        try {
            map = (MemorySegment) MasonAtmosphere.FOG_MAP_CREATE.invokeExact(cells, cellSize);
        } catch (Throwable t) {
            throw MasonAtmosphere.rethrow(t);
        }
        if (map.equals(MemorySegment.NULL)) {
            arena.close();
            throw new IllegalArgumentException(MasonAtmosphere.lastError());
        }
    }

    static MemorySegment pointer(FogMap map) {
        return map == null ? MemorySegment.NULL : map.live();
    }

    private MemorySegment live() {
        if (map == null) throw new IllegalStateException("fog map closed");
        return map;
    }

    /** Moves the window's lowest cell to ({@code x}, {@code z}), asking for the cells that are new to it. */
    public void move(long x, long z, Fill fill) {
        place(x, z, false, fill);
    }

    /** {@link #move}, forgetting what the map holds: the cells mean something else now (another world). */
    public void restart(long x, long z, Fill fill) {
        place(x, z, true, fill);
    }

    private void place(long x, long z, boolean refill, Fill fill) {
        try {
            int count = (int) MasonAtmosphere.FOG_MAP_MOVE.invokeExact(live(), x, z, refill ? 1 : 0, fills);
            MasonAtmosphere.check(Math.min(count, 0), "matm_fog_map_move");
            for (int i = 0; i < count; i++) fill.fill(new Cells(fills.asSlice(i * FILL_BYTES, FILL_BYTES)));
            MasonAtmosphere.check((int) MasonAtmosphere.FOG_MAP_COMMIT.invokeExact(map), "matm_fog_map_commit");
        } catch (Throwable t) {
            throw MasonAtmosphere.rethrow(t);
        }
    }

    /** How far, in blocks, the eye may be from the window's centre along either axis. */
    public float slack() {
        return (0.5f - REACH) * cells * cellSize;
    }

    @Override
    public void close() {
        if (map == null) return;
        try {
            MasonAtmosphere.FOG_MAP_DESTROY.invokeExact(map);
        } catch (Throwable t) {
            throw MasonAtmosphere.rethrow(t);
        } finally {
            map = null;
            arena.close();
        }
    }
}
