package com.openmason.engine.rendering.volume;

import com.openmason.engine.cenda.NativeApi;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.invoke.MethodHandle;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.FloatBuffer;
import java.nio.IntBuffer;

import static com.openmason.engine.rendering.volume.VolumeInputs.ADDR;
import static com.openmason.engine.rendering.volume.VolumeInputs.I32;
import static com.openmason.engine.rendering.volume.VolumeInputs.I64;
import static com.openmason.engine.rendering.volume.VolumeInputs.check;
import static com.openmason.engine.rendering.volume.VolumeInputs.live;

/**
 * A window of an endless grid of cells on one or more textures of the same size, addressed toroidally (texel = cell
 * modulo size, wrap mode REPEAT), so that moving it writes only the cells it has not had before ({@code mvi_map_*},
 * #185). The host only says what is in the cells it is asked for: strip by strip ({@link #move}), or tile by tile where
 * tiles may not be ready yet ({@link #updateTiles}). A map that stays put is {@link #refill}ed whole.
 *
 * <p>GL thread only; the GL state is left as it was.
 */
public final class StreamedMap implements AutoCloseable {

    /** A texture's format and what the host writes per cell. */
    public enum Format {
        /** One byte. */
        R8(1),
        /** Four bytes. */
        RGBA8(4),
        /** Floats from here on. */
        R16F(4), RG16F(8), RGB16F(12), RGBA16F(16);

        private final int cellBytes;

        Format(int cellBytes) {
            this.cellBytes = cellBytes;
        }
    }

    /** Cells to write: {@code width * height} of them from ({@code x}, {@code z}) on, x fastest, in every texture. */
    public static final class Cells {
        private final long x;
        private final long z;
        private final int width;
        private final int height;
        private final ByteBuffer[] data;

        private Cells(MemorySegment fill, Format[] formats) {
            x = fill.get(I64, 0);
            z = fill.get(I64, 8);
            width = fill.get(I32, 16);
            height = fill.get(I32, 20);
            data = new ByteBuffer[formats.length];
            for (int i = 0; i < data.length; i++) {
                data[i] = fill.get(ADDR, 24 + 8L * i).reinterpret((long) width * height * formats[i].cellBytes)
                    .asByteBuffer().order(ByteOrder.nativeOrder());
            }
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

        /** The memory of texture {@code texture}, valid during the call that hands it out. */
        public ByteBuffer bytes(int texture) {
            return data[texture];
        }

        public IntBuffer ints(int texture) {
            return data[texture].asIntBuffer();
        }

        public FloatBuffer floats(int texture) {
            return data[texture].asFloatBuffer();
        }
    }

    @FunctionalInterface
    public interface Fill {
        /** Writes every cell of {@code cells}, whose memory holds anything before. */
        void fill(Cells cells);
    }

    @FunctionalInterface
    public interface Tiles {
        /** What fills tile ({@code x}, {@code z}), or null while it is not ready. */
        Fill tile(long x, long z);
    }

    private static final MethodHandle CREATE = VolumeInputs.maker("mvi_map_create", ADDR);
    private static final MethodHandle DESTROY = VolumeInputs.destroyer("mvi_map_destroy");
    private static final MethodHandle TEXTURES = VolumeInputs.status("mvi_map_textures", ADDR, ADDR);
    private static final MethodHandle GPU_BYTES = VolumeInputs.bytes("mvi_map_gpu_bytes");
    private static final MethodHandle MOVE = VolumeInputs.status("mvi_map_move", ADDR, I64, I64, I32, ADDR);
    private static final MethodHandle TILES = VolumeInputs.status("mvi_map_tiles", ADDR, I64, I64, I32, ADDR, I32);
    private static final MethodHandle TILE = VolumeInputs.status("mvi_map_tile", ADDR, I64, I64, ADDR);
    private static final MethodHandle TILE_MISSING = VolumeInputs.status("mvi_map_tile_missing", ADDR, I64, I64);
    private static final MethodHandle CLEAR_TILES = VolumeInputs.status("mvi_map_clear_tiles", ADDR);
    private static final MethodHandle UPLOAD = VolumeInputs.status("mvi_map_upload", ADDR);

    private static final int MAX_TEXTURES = 4;
    private static final long FILL_BYTES = 24 + 8 * MAX_TEXTURES;

    private final Format[] formats;
    private final int[] textures;
    private final Arena arena = Arena.ofConfined();
    private final MemorySegment fills = arena.allocate(2 * FILL_BYTES, 8);
    private final MemorySegment wanted;
    private final int places;
    private MemorySegment map;

    private StreamedMap(int width, int height, int tile, boolean clamp, Format... formats) {
        if (formats.length > MAX_TEXTURES) throw new IllegalArgumentException("a map has at most " + MAX_TEXTURES + " textures");
        VolumeInputs.requireGl();
        this.formats = formats.clone();
        places = tile > 0 ? (width / tile) * (height / tile) : 0;
        wanted = arena.allocate(I64, 3L * Math.max(places, 1));
        MemorySegment desc = arena.allocate(40, 4);
        desc.setAtIndex(I32, 0, width);
        desc.setAtIndex(I32, 1, height);
        desc.setAtIndex(I32, 2, formats.length);
        for (int i = 0; i < formats.length; i++) desc.setAtIndex(I32, 3 + i, formats[i].ordinal());
        desc.setAtIndex(I32, 7, tile);
        desc.setAtIndex(I32, 8, clamp ? 1 : 0);
        try {
            map = VolumeInputs.made((MemorySegment) CREATE.invokeExact(desc));
            MemorySegment names = arena.allocate(I32, MAX_TEXTURES);
            check((int) TEXTURES.invokeExact(map, names));
            textures = names.asSlice(0, 4L * formats.length).toArray(I32);
        } catch (Throwable t) {
            arena.close();
            throw NativeApi.rethrow(t);
        }
    }

    /** A map of {@code size}^2 cells to {@link #move}, zero at first. */
    public static StreamedMap window(int size, Format... formats) {
        return new StreamedMap(size, size, 0, false, formats);
    }

    /** A map of {@code tiles}^2 tiles of {@code tileCells}^2 cells for {@link #updateTiles}, zero at first. */
    public static StreamedMap tiled(int tileCells, int tiles, Format... formats) {
        return new StreamedMap(tileCells * tiles, tileCells * tiles, tileCells, false, formats);
    }

    /** A map to {@link #refill}, zero at first; {@code repeat} or clamped to its edge. */
    public static StreamedMap still(int width, int height, boolean repeat, Format... formats) {
        return new StreamedMap(width, height, 0, !repeat, formats);
    }

    /** Moves the window's lowest cell to ({@code x}, {@code z}), asking for the cells that are new to it. */
    public void move(long x, long z, Fill fill) {
        place(x, z, false, fill);
    }

    /** {@link #move}, forgetting what the map holds: the cells mean something else now (another world). */
    public void restart(long x, long z, Fill fill) {
        place(x, z, true, fill);
    }

    /** Writes all of a map that stays put. */
    public void refill(Fill fill) {
        place(0, 0, true, fill);
    }

    private void place(long x, long z, boolean refill, Fill fill) {
        try {
            int count = check((int) MOVE.invokeExact(live(map), x, z, refill ? 1 : 0, fills));
            if (count == 0) return;
            for (int i = 0; i < count; i++) fill.fill(new Cells(fills.asSlice(i * FILL_BYTES, FILL_BYTES), formats));
            check((int) UPLOAD.invokeExact(map));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /**
     * Brings the tiles within {@code radius} of tile ({@code x}, {@code z}) onto the map as they are ready, at most
     * {@code budget} a call; the place of one that is not ready is zero.
     */
    public void updateTiles(long x, long z, int radius, int budget, Tiles tiles) {
        try {
            int count = check((int) TILES.invokeExact(live(map), x, z, radius, wanted, places));
            int uploads = 0;
            for (int i = 0; i < count; i++) {
                long tx = wanted.getAtIndex(I64, 3L * i);
                long tz = wanted.getAtIndex(I64, 3L * i + 1);
                Fill fill = tiles.tile(tx, tz);
                if (fill == null) {
                    if (wanted.getAtIndex(I64, 3L * i + 2) != 0) check((int) TILE_MISSING.invokeExact(map, tx, tz));
                } else if (uploads++ < budget) {
                    check((int) TILE.invokeExact(map, tx, tz, fills));
                    fill.fill(new Cells(fills, formats));
                    check((int) UPLOAD.invokeExact(map));
                }
            }
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** Zeroes every tile: they belong to another world. */
    public void clearTiles() {
        try {
            check((int) CLEAR_TILES.invokeExact(live(map)));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** GL texture name {@code i}. */
    public int texture(int i) {
        return textures[i];
    }

    public long gpuBytes() {
        return VolumeInputs.gpuBytes(GPU_BYTES, map);
    }

    @Override
    public void close() {
        if (map == null) return;
        VolumeInputs.destroy(DESTROY, map);
        map = null;
        arena.close();
    }
}
