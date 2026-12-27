package com.openmason.engine.ui.paint;

/** A rectangle with rounded corners: radii of the top-left, top-right, bottom-right and bottom-left corner. */
public record RRect(float left, float top, float right, float bottom, float topLeft, float topRight, float bottomRight,
                    float bottomLeft) {

    public static RRect makeXYWH(float x, float y, float w, float h, float radius) {
        return makeXYWH(x, y, w, h, radius, radius, radius, radius);
    }

    public static RRect makeXYWH(float x, float y, float w, float h, float tl, float tr, float br, float bl) {
        return new RRect(x, y, x + w, y + h, tl, tr, br, bl);
    }

    public static RRect makeLTRB(float l, float t, float r, float b, float radius) {
        return new RRect(l, t, r, b, radius, radius, radius, radius);
    }
}
