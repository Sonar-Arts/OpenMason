package com.openmason.engine.ui.paint;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;

/** Immutable pixels: copied in, encoded, or borrowed from a GL texture. */
public final class Image extends NativeObject {

    /** Decoded pixels, tightly packed rows, top row first. */
    public record Pixels(int width, int height, byte[] bytes) {
    }

    private final int width;
    private final int height;

    private Image(MemorySegment address) {
        super(address);
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment size = arena.allocate(Mp.I32, 2);
            Mp.check(() -> (int) Mp.IMAGE_SIZE.invokeExact(address, size, size.asSlice(4)));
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
            return new Image(Mp.object(() -> (MemorySegment) Mp.IMAGE_FROM_PIXELS.invokeExact(data, width, height,
                rowBytes, format.ordinal())));
        }
    }

    /**
     * An encoded picture (PNG, JPEG, GIF, WebP), decoded on first use.
     *
     * @throws IllegalArgumentException when the bytes are not a picture
     */
    public static Image makeDeferredFromEncodedBytes(byte[] bytes) {
        return new Image(Mp.withBytes(bytes, Mp.IMAGE_FROM_ENCODED));
    }

    /**
     * Shows a premultiplied RGBA8 {@code GL_TEXTURE_2D} without copying. GL thread only; close it before the texture
     * goes.
     */
    public static Image borrowTexture(MasonPaint.GlContext context, int texture, int width, int height,
                                      boolean bottomLeft) {
        return new Image(Mp.object(() -> (MemorySegment) Mp.IMAGE_FROM_TEXTURE.invokeExact(context.address(), texture,
            width, height, bottomLeft ? 1 : 0)));
    }

    /**
     * Decodes an encoded picture to {@code format}, unpremultiplied pixels exactly as stored.
     *
     * @throws IllegalArgumentException when the bytes are not a complete picture
     */
    public static Pixels decode(byte[] encoded, PixelFormat format) {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment data = Mp.copy(arena, encoded);
            MemorySegment size = arena.allocate(Mp.I32, 2);
            decode(data, encoded.length, format, size, MemorySegment.NULL);
            int w = size.getAtIndex(Mp.I32, 0);
            int h = size.getAtIndex(Mp.I32, 1);
            MemorySegment out = arena.allocate((long) w * h * 4);
            decode(data, encoded.length, format, size, out);
            return new Pixels(w, h, out.toArray(Mp.I8));
        }
    }

    private static void decode(MemorySegment data, long length, PixelFormat format, MemorySegment size,
                               MemorySegment out) {
        if (Mp.integer(() -> (int) Mp.DECODE_PIXELS.invokeExact(data, length, format.ordinal(), size,
            size.asSlice(4), out, out.byteSize())) < 0) {
            throw new IllegalArgumentException(Mp.lastError());
        }
    }

    /** This image's pixels in {@code format}. Not for a borrowed texture. */
    public Pixels readPixels(PixelFormat format) {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment out = arena.allocate((long) width * height * 4);
            Mp.check(() -> (int) Mp.IMAGE_READ_PIXELS.invokeExact(address(), format.ordinal(), out, out.byteSize()));
            return new Pixels(width, height, out.toArray(Mp.I8));
        }
    }

    public int getWidth() {
        return width;
    }

    public int getHeight() {
        return height;
    }

    public Image makeSubset(int x, int y, int w, int h) {
        return new Image(Mp.object(() -> (MemorySegment) Mp.IMAGE_SUBSET.invokeExact(address(), x, y, w, h)));
    }

    /** @param localMatrix image pixels to drawing coordinates, or null for none */
    public Shader makeShader(FilterTileMode tileX, FilterTileMode tileY, SamplingMode sampling, Matrix33 localMatrix) {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment m = localMatrix == null ? MemorySegment.NULL : arena.allocateFrom(Mp.F32, localMatrix.mat());
            return new Shader(Mp.object(() -> (MemorySegment) Mp.SHADER_IMAGE.invokeExact(address(), tileX.ordinal(),
                tileY.ordinal(), sampling.ordinal(), m)));
        }
    }
}
