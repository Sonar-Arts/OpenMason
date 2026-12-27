package com.openmason.engine.ui.paint;

import java.lang.foreign.MemorySegment;

/** A typeface at a size. */
public final class Font extends NativeObject {

    private static final int SUBPIXEL = 1;
    private static final int EMBOLDEN = 2;
    private static final int SLIGHT_HINTING = 4;

    private final Typeface typeface;
    private final float size;
    private int flags;
    private float skewX;
    private FontMetrics metrics;

    public Font(Typeface typeface, float size) {
        super(Mp.object(() -> (MemorySegment) Mp.FONT_CREATE.invokeExact(typeface.address(), size)));
        this.typeface = typeface;
        this.size = size;
    }

    public float getSize() {
        return size;
    }

    public Typeface getTypeface() {
        return typeface;
    }

    public boolean isSubpixel() {
        return (flags & SUBPIXEL) != 0;
    }

    public boolean isEmboldened() {
        return (flags & EMBOLDEN) != 0;
    }

    /** Glyphs sit at fractional positions and hint lightly: text that scales smoothly. */
    public Font setSubpixel(boolean on) {
        return style(on ? flags | SUBPIXEL | SLIGHT_HINTING : flags & ~(SUBPIXEL | SLIGHT_HINTING), skewX);
    }

    public Font setEmboldened(boolean on) {
        return style(on ? flags | EMBOLDEN : flags & ~EMBOLDEN, skewX);
    }

    /** Slant; negative leans right. */
    public Font setSkewX(float skew) {
        return style(flags, skew);
    }

    private Font style(int newFlags, float skew) {
        flags = newFlags;
        skewX = skew;
        metrics = null;
        Mp.check(() -> (int) Mp.FONT_STYLE.invokeExact(address(), newFlags, skew));
        return this;
    }

    public FontMetrics getMetrics() {
        if (metrics == null) {
            MemorySegment out = Scratch.get().floats;
            Mp.check(() -> (int) Mp.FONT_METRICS.invokeExact(address(), out));
            metrics = new FontMetrics(out.getAtIndex(Mp.F32, 0), out.getAtIndex(Mp.F32, 1));
        }
        return metrics;
    }

    /** Advance width of {@code text} in pixels. */
    public float measureTextWidth(String text) {
        Scratch s = Scratch.get();
        int length = s.text(text);
        try {
            return (float) Mp.FONT_MEASURE.invokeExact(address(), s.text, length);
        } catch (Throwable t) {
            throw Mp.rethrow(t);
        }
    }

    /** Glyph of {@code codePoint}, 0 when the typeface has none. */
    public int getUTF32Glyph(int codePoint) {
        return Mp.integer(() -> (int) Mp.FONT_GLYPH.invokeExact(address(), codePoint));
    }
}
