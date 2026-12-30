package com.openmason.engine.ui.masonry;

import org.junit.jupiter.api.Test;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertTrue;

/**
 * Render tests for the panel-side furniture — category tabs, equipment slots, stat rows and
 * panels, tooltips — over the same headless raster rig as {@link MWidgetRenderTest}. Alongside
 * the visible-state rules, these pin two documented promises whole screens are laid out on:
 * {@code MCategoryButton} renders identically to a plain button, and {@code MStatPanel}'s
 * {@code measureHeight()} is exactly what {@code render()} draws and returns — stacked panels
 * overlap the moment those disagree.
 */
class MPanelWidgetsRenderTest {

    private static final int W = 192;
    private static final int H = 112;

    // ── MCategoryButton ──────────────────────────────────────────────────────

    @Test
    void aCategoryButtonIsAPlainButtonWithATag() {
        RasterUiFixture plain = new RasterUiFixture(W, H);
        RasterUiFixture tagged = new RasterUiFixture(W, H);
        new MButton("Video").bounds(16, 16, 120, 28).render(plain.ui);
        MCategoryButton<String> tab = new MCategoryButton<>("video", "Video");
        tab.bounds(16, 16, 120, 28);
        tab.render(tagged.ui);

        assertEquals(0, plain.diff(tagged, 0, 0, W, H),
                "its class doc promises identical rendering to MButton");
        assertEquals("video", tab.tag());
    }

    @Test
    void theActiveTabIsVisiblyMarked() {
        RasterUiFixture idle = new RasterUiFixture(W, H);
        RasterUiFixture active = new RasterUiFixture(W, H);
        new MCategoryButton<>("a", "Video").bounds(16, 16, 120, 28).render(idle.ui);
        MCategoryButton<String> selected = new MCategoryButton<>("a", "Video");
        selected.bounds(16, 16, 120, 28);
        selected.setSelected(true);
        selected.render(active.ui);

        assertTrue(idle.diff(active, 16, 16, 136, 44) > 50,
                "the settings menu marks the open category via selection");
    }

    // ── MStatRow ─────────────────────────────────────────────────────────────

    @Test
    void aStatRowLaysLabelLeftAndValueRight() {
        RasterUiFixture fx = new RasterUiFixture(W, H);
        new MStatRow().label("STR").value("18").bounds(10, 10, 150, 18).render(fx.ui);

        assertTrue(fx.countPainted(10, 12, 45, 27) > 10, "the label starts at the left edge");
        assertTrue(fx.countPainted(135, 12, 160, 27) > 10, "the value ends at the right edge");
        assertEquals(0, fx.countPainted(60, 12, 130, 25), "the middle stays open");
    }

    @Test
    void theStatRowUnderlineBarTracksItsFraction() {
        int cyan = 0xFF00CCFF;
        RasterUiFixture with = new RasterUiFixture(W, H);
        RasterUiFixture without = new RasterUiFixture(W, H);
        new MStatRow().label("STR").value("18").bar(cyan, 0.5f)
                .bounds(10, 10, 150, 18).render(with.ui);
        new MStatRow().label("STR").value("18")
                .bounds(10, 10, 150, 18).render(without.ui);

        assertTrue(with.countExactly(cyan, 15, 26, 70, 29) > 10,
                "the underline covers the filled fraction");
        assertEquals(0, with.countExactly(cyan, 110, 26, 160, 29),
                "and stops at it");
        assertEquals(0, without.countExactly(cyan, 10, 26, 160, 29), "no bar when unconfigured");
    }

    // ── MStatPanel ───────────────────────────────────────────────────────────

    // ── MTooltip ─────────────────────────────────────────────────────────────
}
