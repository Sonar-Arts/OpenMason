package com.openmason.engine.ui.masonry;

import org.junit.jupiter.api.Test;

import static org.junit.jupiter.api.Assertions.assertArrayEquals;
import static org.junit.jupiter.api.Assertions.assertDoesNotThrow;
import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertTrue;

/**
 * {@link MScreenFx}: the vignette contract (nothing inside the inner radius, capped at the corners,
 * composite cap for a stack), letterbox geometry, and the simple washes. The curve is pinned as a
 * pure function and then again in pixels, so the painter cannot drift from it.
 */
class MScreenFxTest {

    private static final int W = 200;
    private static final int H = 120;
    private static final int WHITE = 0xFFFFFFFF;
    private static final float EPS = 1.0e-4f;

    private static int red(int argb) { return (argb >> 16) & 0xFF; }

    /** Red channel of {@code alpha} white over the fixture's background. */
    private static float whiteOver(float alpha) {
        int bg = red(RasterUiFixture.BACKGROUND);
        return bg + alpha * (255 - bg);
    }

// ── Vignette pixels ──────────────────────────────────────────────────────

    // ── What the painters are held to, as their Java version had it ─────────

    /** 0 at the centre, 1 at the middle of each edge. */
    private static float normalisedRadius(float x, float y, float w, float h) {
        return (float) Math.hypot((x - w / 2f) / (w / 2f), (y - h / 2f) / (h / 2f));
    }

    /** Nothing inside {@code inner}, a smooth rise to {@code peak} just short of the corners. */
    private static float vignetteAlpha(float r, float peak, float inner) {
        float outer = Math.max(inner + 0.05f, (float) Math.sqrt(2) - 0.06f);
        float t = Math.clamp((r - inner) / (outer - inner), 0f, 1f);
        return peak * t * t * (3f - 2f * t);
    }

    /** Opacity of layers drawn over one another. */
    private static float compositeAlpha(float... alphas) {
        float through = 1f;
        for (float a : alphas) through *= 1f - a;
        return 1f - through;
    }

    // ── Vignette pixels ──────────────────────────────────────────────────────

    @Test
    void thePaintedVignetteLeavesTheCentreUntouchedAndIsCappedInTheCorners() {
        for (float inner : new float[]{0.5f, 0.82f}) {
            RasterUiFixture fx = new RasterUiFixture(W, H);
            MScreenFx.vignette(fx.canvas, W, H, WHITE, 1f, inner);   // asks for far more than the cap

            for (int y = 0; y < H; y++) {
                for (int x = 0; x < W; x++) {
                    float r = normalisedRadius(x + 0.5f, y + 0.5f, W, H);
                    int pixel = fx.bitmap.colorAt(x, y);
                    if (r <= inner - 0.02f) {
                        assertEquals(RasterUiFixture.BACKGROUND, pixel, "untouched inside the inner radius at " + x + "," + y);
                    }
                    assertTrue(red(pixel) <= whiteOver(MScreenFx.VIGNETTE_MAX_ALPHA) + 2f, "capped at " + x + "," + y);
                }
            }
            for (int[] corner : new int[][]{{0, 0}, {W - 1, 0}, {0, H - 1}, {W - 1, H - 1}}) {
                float got = red(fx.bitmap.colorAt(corner[0], corner[1]));
                assertEquals(whiteOver(MScreenFx.VIGNETTE_MAX_ALPHA), got, 3f, "the corners carry the (capped) peak");
            }
        }
    }

    @Test
    void thePaintedVignetteFollowsTheCurve() {
        RasterUiFixture fx = new RasterUiFixture(W, H);
        MScreenFx.vignette(fx.canvas, W, H, WHITE, 0.4f, 0.5f);
        for (int x = 0; x < W; x += 7) {
            float r = normalisedRadius(x + 0.5f, 10.5f, W, H);
            assertEquals(whiteOver(vignetteAlpha(r, 0.4f, 0.5f)), red(fx.bitmap.colorAt(x, 10)), 4f, "x=" + x);
        }
    }

    @Test
    void aFaintVignetteOrDegenerateInputPaintsNothing() {
        RasterUiFixture fx = new RasterUiFixture(W, H);
        assertDoesNotThrow(() -> {
            MScreenFx.vignette(fx.canvas, W, H, WHITE, 0f, 0.5f);
            MScreenFx.vignette(fx.canvas, W, H, WHITE, Float.NaN, 0.5f);
            MScreenFx.vignette(fx.canvas, 0, H, WHITE, 0.4f, 0.5f);
            MScreenFx.vignette(fx.canvas, W, Float.NaN, WHITE, 0.4f, 0.5f);
            MScreenFx.vignette(null, W, H, WHITE, 0.4f, 0.5f);
            MScreenFx.stackedVignette(fx.canvas, W, H, null, new float[]{0.4f}, null);
            MScreenFx.stackedVignette(fx.canvas, W, H, new int[0], new float[0], new float[0]);
            MScreenFx.stackedVignette(null, W, H, new int[]{WHITE}, new float[]{0.4f}, null);
        });
        assertEquals(0, fx.countPainted(0, 0, W, H));
    }

    // ── Composite cap ────────────────────────────────────────────────────────

    @Test
    void capStackLeavesAQuietStackAlone() {
        assertArrayEquals(new float[]{0.1f, 0.2f}, MScreenFx.capStack(0.1f, 0.2f), EPS);
        assertArrayEquals(new float[]{0f, 0.3f}, MScreenFx.capStack(-1f, 0.3f), EPS);
        assertArrayEquals(new float[]{0f, 0.3f}, MScreenFx.capStack(Float.NaN, 0.3f), EPS);
        assertEquals(0, MScreenFx.capStack((float[]) null).length);
        assertEquals(0, MScreenFx.capStack().length);
    }

    @Test
    void capStackScalesALoudStackUnderTheCapKeepingItsProportions() {
        float[][] stacks = {{0.44f, 0.42f, 0.30f}, {0.45f, 0.45f}, {1f, 1f, 1f, 1f}, {0.4f, 0.1f}, {0.45f, 0.01f}};
        for (float[] stack : stacks) {
            float[] capped = MScreenFx.capStack(stack);
            float composite = compositeAlpha(capped);
            assertTrue(composite <= MScreenFx.VIGNETTE_MAX_ALPHA + EPS, "composite " + composite);
            assertTrue(composite >= MScreenFx.VIGNETTE_MAX_ALPHA - 0.01f, "scaled no further than needed: " + composite);
            float a0 = Math.min(stack[0], MScreenFx.VIGNETTE_MAX_ALPHA), a1 = Math.min(stack[1], MScreenFx.VIGNETTE_MAX_ALPHA);
            assertEquals(a0 / a1, capped[0] / capped[1], 1.0e-3f, "one common factor");
        }
    }

    @Test
    void aPaintedStackRespectsTheCapWhereAPlainPileWouldNot() {
        RasterUiFixture stacked = new RasterUiFixture(W, H);
        RasterUiFixture piled = new RasterUiFixture(W, H);
        int[] colors = {WHITE, WHITE, WHITE};
        float[] peaks = {0.44f, 0.42f, 0.30f};
        float[] inner = {0.5f, 0.5f, 0.82f};
        MScreenFx.stackedVignette(stacked.canvas, W, H, colors, peaks, inner);
        for (int i = 0; i < 3; i++) MScreenFx.vignette(piled.canvas, W, H, colors[i], peaks[i], inner[i]);

        float cap = whiteOver(MScreenFx.VIGNETTE_MAX_ALPHA);
        assertTrue(red(piled.bitmap.colorAt(0, 0)) > cap + 20f, "three separate vignettes pile past the cap");
        for (int y = 0; y < H; y += 3) {
            for (int x = 0; x < W; x += 3) {
                assertTrue(red(stacked.bitmap.colorAt(x, y)) <= cap + 3f, "stack capped at " + x + "," + y);
            }
        }
        assertEquals(cap, red(stacked.bitmap.colorAt(0, 0)), 4f);
        assertEquals(RasterUiFixture.BACKGROUND, stacked.bitmap.colorAt(W / 2, H / 2));
    }

    // ── Letterbox ────────────────────────────────────────────────────────────

    @Test
    void letterboxRectsAtRestHalfwayAndFullyIn() {
        float fraction = 0.125f;   // 15 px of 120
        float[] amounts = {0f, 0.5f, 1f};
        float[] heights = {0f, 8f, 15f};   // round(7.5) = 8
        for (int i = 0; i < amounts.length; i++) {
            assertEquals(heights[i], MScreenFx.letterboxHeight(H, amounts[i], fraction), EPS);

            RasterUiFixture fx = new RasterUiFixture(W, H);
            MScreenFx.letterbox(fx.canvas, W, H, amounts[i], fraction);
            int black = 0xFF000000;
            assertEquals((int) (2 * W * heights[i]), fx.countExactly(black, 0, 0, W, H), "painted area at " + amounts[i]);
            assertEquals((int) (W * heights[i]), fx.countExactly(black, 0, 0, W, (int) heights[i]), "top bar");
            assertEquals(0, fx.countPainted(0, (int) heights[i], W, H - (int) heights[i]), "the picture between the bars is untouched");
        }
    }

    @Test
    void letterboxClampsItsInputs() {
        assertEquals(MScreenFx.letterboxHeight(H, 1f, 0.11f), MScreenFx.letterboxHeight(H, 7f, 0.11f), 0f);
        assertEquals(0f, MScreenFx.letterboxHeight(H, -1f, 0.11f), 0f);
        assertEquals(0f, MScreenFx.letterboxHeight(H, Float.NaN, 0.11f), 0f);
        assertEquals(0f, MScreenFx.letterboxHeight(H, 1f, Float.NaN), 0f);
        assertEquals(0f, MScreenFx.letterboxHeight(0f, 1f, 0.11f), 0f);
        assertEquals(H / 2f, MScreenFx.letterboxHeight(H, 1f, 3f), 0f, "two bars can never cover more than the window");
        assertEquals(Math.round(H * MScreenFx.LETTERBOX_FRACTION), MScreenFx.letterboxHeight(H, 1f, MScreenFx.LETTERBOX_FRACTION), 0f);

        assertDoesNotThrow(() -> MScreenFx.letterbox(null, W, H, 1f, 0.1f));
    }

    // ── Flash, scrim, ring ───────────────────────────────────────────────────

    @Test
    void flashWashesTheWholeScreenByItsAlpha() {
        RasterUiFixture none = new RasterUiFixture(W, H);
        RasterUiFixture half = new RasterUiFixture(W, H);
        RasterUiFixture full = new RasterUiFixture(W, H);
        MScreenFx.flash(none.canvas, W, H, WHITE, 0f);
        MScreenFx.flash(none.canvas, W, H, WHITE, Float.NaN);
        MScreenFx.flash(none.canvas, W, H, 0x00FFFFFF, 1f);
        MScreenFx.flash(half.canvas, W, H, WHITE, 0.5f);
        MScreenFx.flash(full.canvas, W, H, WHITE, 3f);

        assertEquals(0, none.countPainted(0, 0, W, H));
        assertEquals(W * H, full.countExactly(WHITE, 0, 0, W, H), "alpha is clamped to 1");
        assertEquals(W * H, half.countPainted(0, 0, W, H));
        assertEquals(whiteOver(0.5f), red(half.bitmap.colorAt(W / 2, H / 2)), 2f);
    }

    @Test
    void scrimIsTheDeepOverlayTokenScaledByAlpha() {
        RasterUiFixture white = new RasterUiFixture(W, H);
        RasterUiFixture half = new RasterUiFixture(W, H);
        white.canvas.clear(WHITE);
        half.canvas.clear(WHITE);
        MScreenFx.scrim(white.canvas, W, H, 1f);
        MScreenFx.scrim(half.canvas, W, H, 0.5f);

        float deep = ((MStyle.OVERLAY_DEEP >>> 24) & 0xFF) / 255f;
        assertEquals(255f * (1f - deep), red(white.bitmap.colorAt(10, 10)), 2f);
        assertEquals(255f * (1f - deep * 0.5f), red(half.bitmap.colorAt(10, 10)), 2f);
    }

    @Test
    void theRingIsAStrokeNotADisc() {
        RasterUiFixture fx = new RasterUiFixture(W, H);
        MScreenFx.expandingRing(fx.canvas, 100f, 60f, 40f, MStyle.TEXT_ACCENT, 1f, 4f);
        assertEquals(0, fx.countPainted(80, 40, 120, 80), "hollow in the middle");
        assertTrue(fx.countExactly(MStyle.TEXT_ACCENT, 138, 55, 142, 65) > 10, "solid on the circle");
        assertEquals(0, fx.countPainted(0, 0, 50, H), "nothing beyond the stroke");

        RasterUiFixture wider = new RasterUiFixture(W, H);
        MScreenFx.expandingRing(wider.canvas, 100f, 60f, 50f, MStyle.TEXT_ACCENT, 0.5f, 4f);
        assertTrue(fx.diff(wider, 0, 0, W, H) > 200, "a later frame of the ring is a different picture");
        assertEquals(0, wider.countExactly(MStyle.TEXT_ACCENT, 0, 0, W, H), "and fainter");

        RasterUiFixture none = new RasterUiFixture(W, H);
        assertDoesNotThrow(() -> {
            MScreenFx.expandingRing(none.canvas, 100f, 60f, 0f, WHITE, 1f, 4f);
            MScreenFx.expandingRing(none.canvas, 100f, 60f, 40f, WHITE, 0f, 4f);
            MScreenFx.expandingRing(none.canvas, 100f, 60f, 40f, WHITE, 1f, 0f);
            MScreenFx.expandingRing(none.canvas, Float.NaN, 60f, 40f, WHITE, 1f, 4f);
            MScreenFx.expandingRing(null, 100f, 60f, 40f, WHITE, 1f, 4f);
        });
        assertEquals(0, none.countPainted(0, 0, W, H));
    }
}
