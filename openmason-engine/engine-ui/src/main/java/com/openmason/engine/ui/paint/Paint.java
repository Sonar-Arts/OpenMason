package com.openmason.engine.ui.paint;

import com.openmason.engine.ui.abi.PaintAbi.mp_paint;

import java.lang.foreign.MemorySegment;

/**
 * How something is drawn. A plain Java value: it is copied into each drawing call, so there is nothing to free. A new
 * one is an opaque black, anti-aliased fill.
 */
public final class Paint implements AutoCloseable {

    /** Size of {@code mp_paint}. */
    static final long BYTES = mp_paint.BYTES;

    private int argb = 0xFF000000;
    private float alpha = 1f;
    private float strokeWidth;
    private boolean antiAlias = true;
    private PaintMode mode = PaintMode.FILL;
    private PaintStrokeCap cap = PaintStrokeCap.BUTT;
    private PaintStrokeJoin join = PaintStrokeJoin.MITER;
    private Shader shader;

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

    MemorySegment write(MemorySegment to) {
        mp_paint.set_argb(to, argb);
        mp_paint.set_alpha(to, alpha);
        mp_paint.set_stroke_width(to, strokeWidth);
        mp_paint.set_flags(to, (antiAlias ? 1 : 0) | (mode == PaintMode.STROKE ? 2 : 0) | cap.ordinal() << 4
            | join.ordinal() << 6);
        mp_paint.set_shader(to, NativeObject.addressOf(shader));
        mp_paint.set_color_filter(to, MemorySegment.NULL); // no colour filter
        return to;
    }

    /** Nothing to free: here so a paint can sit in a try-with-resources. */
    @Override
    public void close() {
    }
}
