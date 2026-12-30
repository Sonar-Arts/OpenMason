package com.openmason.engine.ui.paint;

import java.lang.foreign.MemorySegment;

/** A typeface at a size. {@link Looks} draws and measures with it. */
public final class Font extends NativeObject {

    private final float size;

    public Font(Typeface typeface, float size) {
        super(Mp.object(() -> (MemorySegment) Mp.FONT_CREATE.invokeExact(typeface.address(), size)));
        this.size = size;
    }

    public float getSize() {
        return size;
    }
}
