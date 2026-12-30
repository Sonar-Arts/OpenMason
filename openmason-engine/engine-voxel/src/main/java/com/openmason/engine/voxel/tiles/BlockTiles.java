package com.openmason.engine.voxel.tiles;

import com.openmason.engine.cenda.NativeApi;
import com.openmason.engine.diagnostics.GpuMemoryTracker;
import com.openmason.engine.rendering.CendaRender;

import java.lang.foreign.AddressLayout;
import java.lang.foreign.Arena;
import java.lang.foreign.FunctionDescriptor;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;
import java.lang.invoke.MethodHandle;

/**
 * The texture array block faces are drawn from, and which layer each face has (native: {@code mason/tile_array.h},
 * #189). Equal images share a layer.
 *
 * <pre>{@code
 * tiles.begin();
 * int error = tiles.uniqueLayer(tiles.image(argb, 16, 16));  // layer 0: what a face without one gets
 * int stone = tiles.layer(tiles.image(png));
 * tiles.faces(blockId, null, new int[] {stone, stone, stone, stone, stone, stone});
 * boolean moved = tiles.commit();
 * }</pre>
 *
 * Until {@link #commit} returns, and if a fill fails, the last committed one stays in use. A later fill goes into the
 * same GL texture. The {@code layerOf} lookups may be called from any thread; everything else belongs to one thread,
 * {@link #commit} and {@link #close} to the GL thread.
 */
public final class BlockTiles implements AutoCloseable {

    /** Must equal {@code MTA_ABI_VERSION} in tile_array.h (build-kernels.sh greps this spelling). */
    static final int EXPECTED_ABI = 1;

    /** What {@link #image(byte[])} returns for bytes it cannot read, and "no layer" in {@link #faces}. */
    public static final int NONE = -1;

    /** The layer of a face that was given none. */
    public static final int MISSING_LAYER = 0;

    private static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT;
    private static final ValueLayout.OfLong I64 = ValueLayout.JAVA_LONG;
    private static final ValueLayout.OfByte I8 = ValueLayout.JAVA_BYTE;
    private static final AddressLayout ADDR = ValueLayout.ADDRESS;

    private static final int ERR_ARG = -1, ERR_IMAGE = -2;
    private static final int UNIQUE = 1, NO_TEXTURE = 1;

    private static final NativeApi API = NativeApi.open("Mason tile array", "mta_abi_version", EXPECTED_ABI);
    private static final MethodHandle LAST_ERROR = API.function("mta_last_error", FunctionDescriptor.of(ADDR));
    private static final MethodHandle CREATE = API.function("mta_create", FunctionDescriptor.of(ADDR, I32));
    private static final MethodHandle DESTROY = API.function("mta_destroy", FunctionDescriptor.ofVoid(ADDR));
    private static final MethodHandle BEGIN = API.function("mta_begin", FunctionDescriptor.of(I32, ADDR));
    private static final MethodHandle IMAGE = API.function("mta_image", FunctionDescriptor.of(I32, ADDR, ADDR, I64));
    private static final MethodHandle IMAGE_RGBA =
        API.function("mta_image_rgba", FunctionDescriptor.of(I32, ADDR, ADDR, I32, I32));
    private static final MethodHandle LAYER = API.function("mta_layer", FunctionDescriptor.of(I32, ADDR, I32, I32));
    private static final MethodHandle FACES = API.function("mta_faces", FunctionDescriptor.of(I32, ADDR, I32, ADDR, ADDR));
    private static final MethodHandle AUTHORED =
        API.function("mta_authored", FunctionDescriptor.of(I32, ADDR, I32, ADDR, ADDR, ADDR, I32));
    private static final MethodHandle COMMIT = API.function("mta_commit", FunctionDescriptor.of(I32, ADDR, I32));
    private static final MethodHandle LAYER_OF =
        API.function("mta_layer_of", FunctionDescriptor.of(I32, ADDR, I32, ADDR, I32));
    private static final MethodHandle LAYER_OF_AUTHORED =
        API.function("mta_layer_of_authored", FunctionDescriptor.of(I32, ADDR, I32, ADDR, I32, I32));
    private static final MethodHandle GET = API.function("mta_get", FunctionDescriptor.of(I32, ADDR, ADDR));
    private static final MethodHandle PIXELS = API.function("mta_pixels", FunctionDescriptor.of(I32, ADDR, I32, ADDR));

    private final int tileSize;
    private MemorySegment tiles;
    private int texture;
    private int layerCount;
    private long gpuBytes;

    /** Whether the native library is there and fits. */
    public static boolean isAvailable() {
        return API.available();
    }

    /** @param tileSize pixels a side of every layer; images of other sizes are scaled to it */
    public BlockTiles(int tileSize) {
        API.require();
        this.tileSize = tileSize;
        try {
            tiles = (MemorySegment) CREATE.invokeExact(tileSize);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
        if (tiles.equals(MemorySegment.NULL)) throw new IllegalArgumentException(lastError());
    }

    // ---- filling ---------------------------------------------------------------------------------------------------

    /** Starts a fill, dropping one that was not committed. */
    public void begin() {
        try {
            check((int) BEGIN.invokeExact(live()));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** A PNG or JPEG image's number in this fill, or {@link #NONE} when it cannot be read. */
    public int image(byte[] encoded) {
        try (Arena arena = Arena.ofConfined()) {
            int image = (int) IMAGE.invokeExact(live(), arena.allocateFrom(I8, encoded), (long) encoded.length);
            return image == ERR_IMAGE ? NONE : check(image);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** An image from {@code 0xAARRGGBB} pixels, top row first. */
    public int image(int[] argb, int width, int height) {
        if (argb.length != width * height) throw new IllegalArgumentException("not " + width + " x " + height + " pixels");
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment rgba = arena.allocate(4L * argb.length);
            for (int i = 0; i < argb.length; i++) {
                rgba.set(I8, 4L * i, (byte) (argb[i] >> 16));
                rgba.set(I8, 4L * i + 1, (byte) (argb[i] >> 8));
                rgba.set(I8, 4L * i + 2, (byte) argb[i]);
                rgba.set(I8, 4L * i + 3, (byte) (argb[i] >> 24));
            }
            return check((int) IMAGE_RGBA.invokeExact(live(), rgba, width, height));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** The layer of an image, made on first use: layers are numbered in the order they are asked for. */
    public int layer(int image) {
        return layer(image, 0);
    }

    /** A layer of its own for an image, which no equal image gets either. */
    public int uniqueLayer(int image) {
        return layer(image, UNIQUE);
    }

    private int layer(int image, int flags) {
        try {
            return check((int) LAYER.invokeExact(live(), image, flags));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /**
     * The layers of a block's six sides ({@link #NONE}: not set).
     *
     * @param state one of the block's named states, or null for the block itself
     */
    public void faces(int block, String state, int[] layers) {
        if (layers.length != 6) throw new IllegalArgumentException("a block has six sides");
        try (Arena arena = Arena.ofConfined()) {
            check((int) FACES.invokeExact(live(), block, text(arena, state), arena.allocateFrom(I32, layers)));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** The layers of a shaped model's own face ids; an id given twice keeps the last one. */
    public void authoredFaces(int block, String state, int[] faces, int[] layers) {
        if (faces.length != layers.length) throw new IllegalArgumentException("a layer for every face");
        try (Arena arena = Arena.ofConfined()) {
            check((int) AUTHORED.invokeExact(live(), block, text(arena, state), arena.allocateFrom(I32, faces),
                arena.allocateFrom(I32, layers), faces.length));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /**
     * Uploads the layers and puts the fill in use.
     *
     * @return whether a block of the fill before is gone or has other layers now, so what was built from them is wrong
     */
    public boolean commit() {
        CendaRender.requireGl();
        return commit(0);
    }

    /** {@link #commit} without the GL texture: lookups and {@link #pixels} only. */
    public boolean commitWithoutTexture() {
        return commit(NO_TEXTURE);
    }

    private boolean commit(int flags) {
        try (Arena arena = Arena.ofConfined()) {
            boolean moved = check((int) COMMIT.invokeExact(live(), flags)) == 1;
            MemorySegment info = arena.allocate(16, 8);
            check((int) GET.invokeExact(live(), info));
            texture = info.get(I32, 0);
            layerCount = info.get(I32, 4);
            track(info.get(I64, 8));
            return moved;
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    // ---- the last commit -------------------------------------------------------------------------------------------

    /** The layer of a block's side: the state's if it has one, else the block's, else {@link #MISSING_LAYER}. */
    public int layerOf(int block, String state, int face) {
        try {
            if (state == null) return (int) LAYER_OF.invokeExact(live(), block, MemorySegment.NULL, face);
            try (Arena arena = Arena.ofConfined()) {
                return (int) LAYER_OF.invokeExact(live(), block, arena.allocateFrom(state), face);
            }
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** The layer of an authored face id; one the model gave none has the layer of {@code face}, the side it looks to. */
    public int layerOfAuthored(int block, String state, int authored, int face) {
        try (Arena arena = Arena.ofConfined()) {
            return (int) LAYER_OF_AUTHORED.invokeExact(live(), block, text(arena, state), authored, face);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** The {@code GL_TEXTURE_2D_ARRAY}, mipmapped and repeating; 0 before the first {@link #commit}. */
    public int texture() {
        return texture;
    }

    public int layerCount() {
        return layerCount;
    }

    /** With mips. */
    public long gpuBytes() {
        return gpuBytes;
    }

    /** One layer as R, G, B, A bytes, top row first. */
    public byte[] pixels(int layer) {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment out = arena.allocate(4L * tileSize * tileSize);
            check((int) PIXELS.invokeExact(live(), layer, out));
            return out.toArray(I8);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    @Override
    public void close() {
        if (tiles == null) return;
        try {
            DESTROY.invokeExact(tiles);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
        tiles = null;
        texture = 0;
        layerCount = 0;
        track(0);
    }

    private void track(long bytes) {
        GpuMemoryTracker tracker = GpuMemoryTracker.getInstance();
        if (gpuBytes > 0) tracker.untrack(GpuMemoryTracker.Category.TEXTURE_ATLAS, gpuBytes);
        if (bytes > 0) tracker.track(GpuMemoryTracker.Category.TEXTURE_ATLAS, bytes);
        gpuBytes = bytes;
    }

    /** The native {@code mta_tiles}, for the engine's other native APIs. */
    public MemorySegment pointer() {
        return live();
    }

    private MemorySegment live() {
        if (tiles == null) throw new IllegalStateException("closed");
        return tiles;
    }

    private static MemorySegment text(Arena arena, String s) {
        return s == null ? MemorySegment.NULL : arena.allocateFrom(s);
    }

    private static int check(int result) {
        if (result >= 0) return result;
        if (result == ERR_ARG) throw new IllegalArgumentException(lastError());
        throw new IllegalStateException(lastError());
    }

    private static String lastError() {
        try {
            return NativeApi.text((MemorySegment) LAST_ERROR.invokeExact());
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }
}
