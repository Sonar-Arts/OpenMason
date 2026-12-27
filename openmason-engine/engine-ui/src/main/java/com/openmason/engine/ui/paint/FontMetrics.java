package com.openmason.engine.ui.paint;

/**
 * Vertical extents of a font in pixels.
 *
 * @param ascent  distance to the top of the tallest glyphs; negative, because y grows downwards
 * @param descent distance below the baseline
 */
public record FontMetrics(float ascent, float descent) {

    public float getAscent() {
        return ascent;
    }

    public float getDescent() {
        return descent;
    }
}
