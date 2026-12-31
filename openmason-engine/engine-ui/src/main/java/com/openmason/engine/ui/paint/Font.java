package com.openmason.engine.ui.paint;

import com.openmason.engine.ui.abi.PaintAbi;

/** A typeface at a size. {@link Looks} draws and measures with it. */
public final class Font extends NativeObject {

    private final float size;

    public Font(Typeface typeface, float size) {
        super(PaintAbi.mp_font_create(typeface.address(), size));
        this.size = size;
    }

    public float getSize() {
        return size;
    }
}
