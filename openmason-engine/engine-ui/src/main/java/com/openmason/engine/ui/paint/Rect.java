package com.openmason.engine.ui.paint;

/** A rectangle by its edges. */
public record Rect(float left, float top, float right, float bottom) {

    public static Rect makeLTRB(float l, float t, float r, float b) {
        return new Rect(l, t, r, b);
    }

    public static Rect makeXYWH(float x, float y, float w, float h) {
        return new Rect(x, y, x + w, y + h);
    }

    public static Rect makeWH(float w, float h) {
        return new Rect(0, 0, w, h);
    }

    public float getLeft() {
        return left;
    }

    public float getTop() {
        return top;
    }

    public float getRight() {
        return right;
    }

    public float getBottom() {
        return bottom;
    }

    public float getWidth() {
        return right - left;
    }

    public float getHeight() {
        return bottom - top;
    }
}
