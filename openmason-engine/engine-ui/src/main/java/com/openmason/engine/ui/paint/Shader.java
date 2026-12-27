package com.openmason.engine.ui.paint;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;

/** Gives every pixel its own colour: a gradient, a (repeating) image or an effect. */
public final class Shader extends NativeObject {

    Shader(MemorySegment address) {
        super(address);
    }

    /** Colours interpolate premultiplied; {@code positions} rise from 0 (centre) to 1 (radius). */
    public static Shader makeRadialGradient(float x, float y, float radius, int[] colors, float[] positions) {
        if (colors.length != positions.length) {
            throw new IllegalArgumentException(colors.length + " colours, " + positions.length + " positions");
        }
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment c = arena.allocateFrom(Mp.I32, colors);
            MemorySegment p = arena.allocateFrom(Mp.F32, positions);
            return new Shader(Mp.object(
                () -> (MemorySegment) Mp.SHADER_RADIAL.invokeExact(x, y, radius, c, p, colors.length)));
        }
    }
}
