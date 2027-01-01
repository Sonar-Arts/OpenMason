package com.openmason.engine.entity.model;

import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;

/**
 * What a material looks like: an RGBA8 picture, top row first, as authored, and a colour that multiplies it when drawn (Blender /
 * glTF semantics). A material of a colour alone has one white pixel. The pixels lie in native memory, a loaded model's in the model.
 */
public final class MaterialImage {

    private final int width, height;
    private final MemorySegment pixels;
    private final float[] baseColor;

    /** @param baseColor RGBA, or null for white */
    MaterialImage(int width, int height, MemorySegment pixels, float[] baseColor) {
        this.width = width;
        this.height = height;
        this.pixels = pixels;
        this.baseColor = baseColor;
    }

    public int width() {
        return width;
    }

    public int height() {
        return height;
    }

    /** Four bytes a pixel; keep the segment for as long as something reads from its address. */
    public MemorySegment pixels() {
        return pixels;
    }

    /** A copy of the pixels, for who computes on them. */
    public byte[] rgba() {
        return pixels.toArray(ValueLayout.JAVA_BYTE);
    }

    /** RGBA, or null for white; a copy. */
    public float[] baseColor() {
        return baseColor == null ? null : baseColor.clone();
    }
}
