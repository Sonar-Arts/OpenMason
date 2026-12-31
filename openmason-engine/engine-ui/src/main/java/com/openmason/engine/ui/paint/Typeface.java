package com.openmason.engine.ui.paint;

import com.openmason.engine.ui.abi.PaintAbi;

/** A font file. */
public final class Typeface extends NativeObject {

    private Typeface(byte[] data) {
        super(Mp.withBytes(data, PaintAbi::mp_typeface_from_data));
    }

    /** @throws IllegalArgumentException when the bytes are not a font */
    public static Typeface makeFromData(byte[] data) {
        return new Typeface(data);
    }
}
