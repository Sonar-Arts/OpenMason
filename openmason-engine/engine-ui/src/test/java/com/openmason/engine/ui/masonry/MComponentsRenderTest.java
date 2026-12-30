package com.openmason.engine.ui.masonry;

import org.junit.jupiter.api.Test;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertTrue;

/**
 * Headless pixel tests for the newer reusable components ({@link MIconButton},
 * {@link MTabBar}, {@link MProgressBar}, {@link MBadge}, {@link MSectionHeader}),
 * in the same spirit as {@code MWidgetRenderTest}: state the player must be able
 * to see (a live tab, a hover, a fill fraction) has to change actual pixels,
 * and the deterministic renderer makes those diffs sound assertions.
 */
class MComponentsRenderTest {

    private static final int W = 240;
    private static final int H = 96;

    // ─────────────────────────────────────────────── MIconButton

    // ─────────────────────────────────────────────── MTabBar

    // ─────────────────────────────────────────────── MProgressBar

    // ─────────────────────────────────────────────── MBadge

    @Test
    void aBadgePaintsItsPillAndStaysInBounds() {
        RasterUiFixture fx = new RasterUiFixture(W, H);
        new MBadge("3").fillColor(0xFFCC3333).bounds(32, 32, 20, 16).render(fx.ui);

        assertTrue(fx.countExactly(0xFFCC3333, 36, 36, 48, 44) > 20,
                "the pill fill must cover the badge interior");
        assertEquals(0, fx.countPainted(0, 0, 30, H), "nothing left of the badge");
        assertEquals(0, fx.countPainted(56, 0, W, H), "nothing right of it");
    }

    @Test
    void badgeTextShowsOnThePill() {
        RasterUiFixture blank = new RasterUiFixture(W, H);
        RasterUiFixture numbered = new RasterUiFixture(W, H);
        new MBadge("").bounds(32, 32, 24, 16).render(blank.ui);
        new MBadge("12").bounds(32, 32, 24, 16).render(numbered.ui);

        assertTrue(blank.diff(numbered, 32, 32, 56, 48) > 5,
                "the count must actually be legible on the pill");
    }

    // ─────────────────────────────────────────────── MSectionHeader
}
