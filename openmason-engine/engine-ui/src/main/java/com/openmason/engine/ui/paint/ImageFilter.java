package com.openmason.engine.ui.paint;

import java.lang.foreign.MemorySegment;

/** Filters the pixels of what is drawn. */
public final class ImageFilter extends NativeObject {

    private ImageFilter(MemorySegment address) {
        super(address);
    }

    /** What is drawn on top of its blurred, offset shadow. */
    public static ImageFilter makeDropShadow(float dx, float dy, float sigma, int argb) {
        return new ImageFilter(Mp.object(
            () -> (MemorySegment) Mp.IMAGE_FILTER_DROP_SHADOW.invokeExact(dx, dy, sigma, argb)));
    }
}
