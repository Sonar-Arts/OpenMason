package com.openmason.engine.ui.paint;

import java.lang.foreign.MemorySegment;

/** Changes the colours of what is drawn. */
public final class ColorFilter extends NativeObject {

    private ColorFilter(MemorySegment address) {
        super(address);
    }

    /** Multiplies by {@code argb}: white changes nothing. */
    public static ColorFilter makeModulate(int argb) {
        return new ColorFilter(Mp.object(() -> (MemorySegment) Mp.COLOR_FILTER_MODULATE.invokeExact(argb)));
    }
}
