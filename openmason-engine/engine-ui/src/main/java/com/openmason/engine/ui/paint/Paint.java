package com.openmason.engine.ui.paint;

import java.lang.foreign.MemorySegment;

/**
 * How something is drawn. A plain Java value: it is copied into each drawing call, so there is nothing to free. A new
 * one is an opaque black, anti-aliased fill.
 */
public final class Paint implements AutoCloseable {

    /** Size of {@code mp_paint}. */
    static final long BYTES = 40;

    private int argb = 0xFF000000;
    private float alpha = 1f;
    private float strokeWidth;
    private boolean antiAlias = true;
    private PaintMode mode = PaintMode.FILL;
    private PaintStrokeCap cap = PaintStrokeCap.BUTT;
    private PaintStrokeJoin join = PaintStrokeJoin.MITER;
    private Shader shader;
    private ColorFilter colorFilter;
    private ImageFilter imageFilter;

    /** Unpremultiplied {@code 0xAARRGGBB}; replaces the alpha too. */
    public Paint setColor(int color) {
        argb = color;
        alpha = (color >>> 24) * (1 / 255f);
        return this;
    }

    /** Replaces the alpha (0..1), keeping the colour. */
    public Paint setAlphaf(float a) {
        alpha = a;
        return this;
    }

    /** Replaces the alpha (0..255), keeping the colour. */
    public Paint setAlpha(int a) {
        return setAlphaf(a / 255f);
    }

    public Paint setAntiAlias(boolean on) {
        antiAlias = on;
        return this;
    }

    public Paint setMode(PaintMode m) {
        mode = m;
        return this;
    }

    public Paint setStrokeWidth(float width) {
        strokeWidth = width;
        return this;
    }

    public Paint setStrokeCap(PaintStrokeCap c) {
        cap = c;
        return this;
    }

    public Paint setStrokeJoin(PaintStrokeJoin j) {
        join = j;
        return this;
    }

    public Paint setShader(Shader s) {
        shader = s;
        return this;
    }

    public Paint setColorFilter(ColorFilter f) {
        colorFilter = f;
        return this;
    }

    public Paint setImageFilter(ImageFilter f) {
        imageFilter = f;
        return this;
    }

    MemorySegment write(MemorySegment to) {
        to.set(Mp.I32, 0, argb);
        to.set(Mp.F32, 4, alpha);
        to.set(Mp.F32, 8, strokeWidth);
        to.set(Mp.I32, 12, (antiAlias ? 1 : 0) | (mode == PaintMode.STROKE ? 2 : 0) | cap.ordinal() << 4
            | join.ordinal() << 6);
        to.set(Mp.ADDR, 16, NativeObject.addressOf(shader));
        to.set(Mp.ADDR, 24, NativeObject.addressOf(colorFilter));
        to.set(Mp.ADDR, 32, NativeObject.addressOf(imageFilter));
        return to;
    }

    /** Nothing to free: here so a paint can sit in a try-with-resources. */
    @Override
    public void close() {
    }
}
