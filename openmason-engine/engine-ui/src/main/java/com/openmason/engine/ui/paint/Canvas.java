package com.openmason.engine.ui.paint;

import java.lang.foreign.MemorySegment;
import java.lang.ref.Reference;

/**
 * Draws on a {@link MasonPaint.Surface}, immediately: every call is one native call under the canvas's current
 * matrix, clip and layers. Get one from {@link MasonPaint.Surface#canvas()}; it lives as long as its surface and
 * belongs to one thread.
 */
public final class Canvas {

    private final MasonPaint.Surface surface;
    private final Scratch scratch = Scratch.get();

    Canvas(MasonPaint.Surface surface) {
        this.surface = surface;
    }

    /** What native painters draw on. */
    public MemorySegment surfaceAddress() {
        return surface.address();
    }

    private MemorySegment s() {
        return surface.address();
    }

    // ── state ───────────────────────────────────────────────────────────────

    /** @return the save count before the call, for {@link #restoreToCount} */
    public int save() {
        return Mp.integer(() -> (int) Mp.SAVE.invokeExact(s()));
    }

    /**
     * Everything until the matching restore is drawn into a layer, then composited through {@code paint}.
     *
     * @param bounds a hint of the area used, or null for the whole clip
     */
    public int saveLayer(Rect bounds, Paint paint) {
        MemorySegment b = bounds == null ? MemorySegment.NULL
            : scratch.four(0, bounds.left(), bounds.top(), bounds.right(), bounds.bottom());
        int count = Mp.integer(() -> (int) Mp.SAVE_LAYER.invokeExact(s(), b, scratch.paint(paint)));
        Reference.reachabilityFence(paint);
        return count;
    }

    /** {@link #saveLayer} composited at {@code alpha} (0..255). */
    public int saveLayerAlpha(Rect bounds, int alpha) {
        return saveLayer(bounds, new Paint().setAlpha(alpha));
    }

    public int getSaveCount() {
        return Mp.integer(() -> (int) Mp.SAVE_COUNT.invokeExact(s()));
    }

    public Canvas restore() {
        return restoreToCount(getSaveCount() - 1);
    }

    public Canvas restoreToCount(int count) {
        return call(() -> { Mp.RESTORE_TO.invokeExact(s(), count); });
    }

    public Canvas translate(float x, float y) {
        return call(() -> { Mp.TRANSLATE.invokeExact(s(), x, y); });
    }

    public Canvas scale(float x, float y) {
        return call(() -> { Mp.SCALE.invokeExact(s(), x, y); });
    }

    public Canvas rotate(float degrees) {
        return call(() -> { Mp.ROTATE.invokeExact(s(), degrees); });
    }

    public Canvas concat(Matrix33 m) {
        MemorySegment.copy(m.mat(), 0, scratch.floats, Mp.F32, 0, 9);
        return call(() -> { Mp.CONCAT.invokeExact(s(), scratch.floats); });
    }

    public Canvas clipRect(Rect r) {
        return clipRect(r, false);
    }

    public Canvas clipRect(Rect r, boolean antiAlias) {
        return call(() -> { Mp.CLIP_RECT.invokeExact(s(), r.left(), r.top(), r.right(), r.bottom(), antiAlias ? 1 : 0); });
    }

    public Canvas clipRRect(RRect r, boolean antiAlias) {
        return call(() -> { Mp.CLIP_RRECT.invokeExact(s(), rect(r), radii(r), antiAlias ? 1 : 0); });
    }

    public Canvas clipPath(Path p, boolean antiAlias) {
        call(() -> { Mp.CLIP_PATH.invokeExact(s(), p.address(), antiAlias ? 1 : 0); });
        Reference.reachabilityFence(p);
        return this;
    }

    /** True when nothing drawn inside {@code r} could show. */
    public boolean quickReject(Rect r) {
        return Mp.integer(() -> (int) Mp.QUICK_REJECT.invokeExact(s(), r.left(), r.top(), r.right(), r.bottom())) != 0;
    }

    /** The clip in the current coordinates; empty when everything is clipped away. */
    public Rect getLocalClipBounds() {
        MemorySegment f = scratch.floats;
        call(() -> { Mp.CLIP_BOUNDS.invokeExact(s(), f); });
        return new Rect(f.getAtIndex(Mp.F32, 0), f.getAtIndex(Mp.F32, 1), f.getAtIndex(Mp.F32, 2),
            f.getAtIndex(Mp.F32, 3));
    }

    // ── drawing ─────────────────────────────────────────────────────────────

    /** Fills everything with {@code argb}, replacing what was there. */
    public Canvas clear(int argb) {
        surface.clear(argb);
        return this;
    }

    public Canvas drawRect(Rect r, Paint paint) {
        return paint(paint, p -> { Mp.DRAW_RECT.invokeExact(s(), r.left(), r.top(), r.right(), r.bottom(), p); });
    }

    public Canvas drawRRect(RRect r, Paint paint) {
        return paint(paint, p -> { Mp.DRAW_RRECT.invokeExact(s(), rect(r), radii(r), p); });
    }

    public Canvas drawCircle(float cx, float cy, float radius, Paint paint) {
        return paint(paint, p -> { Mp.DRAW_CIRCLE.invokeExact(s(), cx, cy, radius, p); });
    }

    public Canvas drawLine(float x0, float y0, float x1, float y1, Paint paint) {
        return paint(paint, p -> { Mp.DRAW_LINE.invokeExact(s(), x0, y0, x1, y1, p); });
    }

    /** Part of the ellipse inside the box, from {@code start} over {@code sweep} degrees (0 = right, clockwise). */
    public Canvas drawArc(float l, float t, float r, float b, float start, float sweep, boolean includeCenter,
                          Paint paint) {
        return paint(paint, p -> { Mp.DRAW_ARC.invokeExact(s(), l, t, r, b, start, sweep, includeCenter ? 1 : 0, p); });
    }

    public Canvas drawPath(Path path, Paint paint) {
        paint(paint, p -> { Mp.DRAW_PATH.invokeExact(s(), path.address(), p); });
        Reference.reachabilityFence(path);
        return this;
    }

    /** One line of text; {@code (x, y)} is the start of its baseline. */
    public Canvas drawString(String text, float x, float y, Font font, Paint paint) {
        int length = scratch.text(text);
        paint(paint, p -> { Mp.DRAW_TEXT.invokeExact(s(), scratch.text, length, x, y, font.address(), p); });
        Reference.reachabilityFence(font);
        return this;
    }

    public Canvas drawImageRect(Image image, Rect dst) {
        return drawImageRect(image, dst, null);
    }

    public Canvas drawImageRect(Image image, Rect dst, Paint paint) {
        return drawImageRect(image, Rect.makeWH(image.getWidth(), image.getHeight()), dst, SamplingMode.DEFAULT, paint);
    }

    /** The {@code src} part of {@code image} stretched over {@code dst}; pixels outside {@code src} never show. */
    public Canvas drawImageRect(Image image, Rect src, Rect dst, SamplingMode sampling, Paint paint) {
        MemorySegment from = scratch.four(0, src.left(), src.top(), src.right(), src.bottom());
        MemorySegment to = scratch.four(4, dst.left(), dst.top(), dst.right(), dst.bottom());
        paint(paint, p -> { Mp.DRAW_IMAGE.invokeExact(s(), image.address(), from, to, sampling.ordinal(), p); });
        Reference.reachabilityFence(image);
        return this;
    }

    private MemorySegment rect(RRect r) {
        return scratch.four(0, r.left(), r.top(), r.right(), r.bottom());
    }

    private MemorySegment radii(RRect r) {
        return scratch.four(4, r.topLeft(), r.topRight(), r.bottomRight(), r.bottomLeft());
    }

    private Canvas call(Mp.VoidCall c) {
        Mp.run(c);
        return this;
    }

    @FunctionalInterface
    private interface PaintCall {
        void invoke(MemorySegment paint) throws Throwable;
    }

    private Canvas paint(Paint paint, PaintCall c) {
        try {
            c.invoke(scratch.paint(paint));
        } catch (Throwable t) {
            throw Mp.rethrow(t);
        }
        Reference.reachabilityFence(paint);
        return this;
    }
}
