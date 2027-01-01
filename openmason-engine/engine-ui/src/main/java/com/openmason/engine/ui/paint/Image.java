package com.openmason.engine.ui.paint;

import com.openmason.engine.ui.abi.PaintAbi;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;

/** Immutable pixels: copied in, or encoded. */
public final class Image extends NativeObject {

    private final int width;
    private final int height;

    private Image(MemorySegment address) {
        super(address);
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment size = arena.allocate(Mp.I32, 2);
            Mp.checked(PaintAbi.mp_image_size(address, size, size.asSlice(4)));
            width = size.getAtIndex(Mp.I32, 0);
            height = size.getAtIndex(Mp.I32, 1);
        }
    }

    public static Image makeRaster(int width, int height, PixelFormat format, byte[] pixels, long rowBytes) {
        if (pixels.length < rowBytes * height) {
            throw new IllegalArgumentException(pixels.length + " bytes for " + height + " rows of " + rowBytes);
        }
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment data = Mp.copy(arena, pixels);
            return new Image(PaintAbi.mp_image_from_pixels(data, width, height,
                rowBytes, format.ordinal()));
        }
    }

    /**
     * An encoded picture (PNG, JPEG, GIF, WebP), decoded on first use.
     *
     * @throws IllegalArgumentException when the bytes are not a picture
     */
    public static Image makeDeferredFromEncodedBytes(byte[] bytes) {
        return new Image(Mp.withBytes(bytes, PaintAbi::mp_image_from_encoded));
    }

    /**
     * The visible layers of an {@code .omt} texture over each other, at the size of its canvas.
     *
     * @throws IllegalArgumentException when the bytes are none
     */
    public static Image fromOmt(byte[] omt) {
        return new Image(Mp.withBytes(omt, PaintAbi::mp_image_from_omt));
    }

    public int getWidth() {
        return width;
    }

    public int getHeight() {
        return height;
    }

    public Shader makeShader(FilterTileMode tileX, FilterTileMode tileY, SamplingMode sampling) {
        return new Shader(PaintAbi.mp_shader_image(address(), tileX.ordinal(),
            tileY.ordinal(), sampling.ordinal(), MemorySegment.NULL));
    }
}
