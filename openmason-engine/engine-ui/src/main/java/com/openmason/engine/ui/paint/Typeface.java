package com.openmason.engine.ui.paint;

/** A font file. */
public final class Typeface extends NativeObject {

    private Typeface(byte[] data) {
        super(Mp.withBytes(data, Mp.TYPEFACE_FROM_DATA));
    }

    /** @throws IllegalArgumentException when the bytes are not a font */
    public static Typeface makeFromData(byte[] data) {
        return new Typeface(data);
    }
}
