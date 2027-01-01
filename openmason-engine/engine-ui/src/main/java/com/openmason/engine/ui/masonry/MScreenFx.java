package com.openmason.engine.ui.masonry;

import com.openmason.engine.ui.paint.Canvas;
import com.openmason.engine.ui.paint.Looks;

/**
 * Full-screen effects any screen can lay under (or over) its widgets: cinematic letterbox bars, edge
 * vignettes (low health, cold, a charged state), a one-frame flash, a modal scrim and an expanding
 * ring. The caller owns every intensity and animates it through its own {@code update(dt)}; nothing
 * here reads a clock.
 *
 * <p>The scene has to stay readable underneath, so every vignette follows one curve: exactly nothing
 * inside its inner radius, a smooth rise to the peak at the corners, and never more than
 * {@link #VIGNETTE_MAX_ALPHA} anywhere. When several vignettes are up at once,
 * {@link #stackedVignette} scales their peaks down together so the <em>composite</em> respects
 * the same cap. Radii are normalised and elliptical: 0 at the screen centre, 1 at the middle of each
 * edge.
 */
public final class MScreenFx {

    private MScreenFx() {}

    /** Hard cap: no vignette, alone or stacked, is ever more opaque than this, anywhere. */
    public static final float VIGNETTE_MAX_ALPHA = 0.45f;
    /** Share of the window height one letterbox bar takes when fully in (the usual cinematic bar). */
    public static final float LETTERBOX_FRACTION = 0.11f;

    /** Height in pixels of one bar: {@code h × barFraction × amount}, rounded to a whole pixel. */
    public static float letterboxHeight(float h, float amount, float barFraction) {
        return Looks.letterboxHeight(h, amount, barFraction);
    }

    /** Black bars sliding in from the top and bottom edges; {@code amount} 0 = hidden, 1 = fully in. */
    public static void letterbox(Canvas canvas, float w, float h, float amount, float barFraction) {
        if (canvas != null) Looks.letterbox(canvas, w, h, amount, barFraction, 0xFF000000);
    }

    /**
     * {@code peaks}, each first capped at {@link #VIGNETTE_MAX_ALPHA}, then all scaled by one common
     * factor if drawing them over one another would still exceed the cap.
     */
    public static float[] capStack(float... peaks) {
        return peaks == null ? new float[0] : Looks.capVignettes(peaks);
    }

    /** One elliptical edge vignette in {@code color} (its own alpha is ignored; the curve sets it). */
    public static void vignette(Canvas canvas, float w, float h, int color, float peakAlpha, float innerRadius) {
        stackedVignette(canvas, w, h, new int[]{color}, new float[]{peakAlpha}, new float[]{innerRadius});
    }

    /**
     * Several vignettes at once, their peaks passed through {@link #capStack} so the composite never
     * exceeds the cap. Arrays are read up to the shortest length; a missing {@code innerRadii} means 0.5.
     */
    public static void stackedVignette(Canvas canvas, float w, float h, int[] colors, float[] peaks,
                                       float[] innerRadii) {
        if (canvas == null || colors == null || peaks == null) return;
        float[] inner = innerRadii;
        if (inner == null) {
            inner = new float[peaks.length];
            java.util.Arrays.fill(inner, 0.5f);
        }
        Looks.vignettes(canvas, w, h, colors, peaks, inner);
    }

    /** Whole-screen wash of {@code color} at {@code alpha} (multiplied into the colour's own alpha). */
    public static void flash(Canvas canvas, float w, float h, int color, float alpha) {
        if (canvas == null || !(w > 0f) || !(h > 0f) || !(alpha > 0f)) return;
        int faded = MColor.fade(color, alpha);
        if ((faded & 0xFF000000) == 0) return;
        MPainter.fillRect(canvas, 0f, 0f, w, h, faded);
    }

    /** The dark veil behind a modal: {@link MStyle#OVERLAY_DEEP} at {@code alpha} of its strength. */
    public static void scrim(Canvas canvas, float w, float h, float alpha) {
        flash(canvas, w, h, MStyle.OVERLAY_DEEP, alpha);
    }

    /** A stroked circle for impact / ping rings; the caller grows {@code radius} and drops {@code alpha}. */
    public static void expandingRing(Canvas canvas, float cx, float cy, float radius, int color, float alpha,
                                     float width) {
        if (!Float.isFinite(cx) || !Float.isFinite(cy) || !(radius > 0f) || !(width > 0f) || !(alpha > 0f)) return;
        MPainter.strokeCircle(canvas, cx, cy, radius, MColor.fade(color, alpha), width);
    }
}
