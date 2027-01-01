package com.openmason.engine.ui.masonry;

import com.openmason.engine.ui.paint.Canvas;
import com.openmason.engine.ui.paint.Font;
import com.openmason.engine.ui.paint.MasonPaint;
import com.openmason.engine.ui.paint.Typeface;
import org.junit.jupiter.api.Test;

import java.io.InputStream;

import static org.junit.jupiter.api.Assertions.assertArrayEquals;
import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertNotNull;
import static org.junit.jupiter.api.Assertions.assertTrue;

/**
 * Real pixels, no OpenGL: Skija rasterizes to a CPU bitmap, so MasonryUI's painting layer runs
 * headlessly end to end — draw with {@link MPainter}, then read the pixels back. This is the
 * proof-of-concept for testing MasonryUI rendering at all; anti-aliased edges blend, so probes
 * sit well inside or well outside shapes rather than on their boundaries.
 */
class MPainterRasterTest {

    private static final int SIZE = 64;
    private static final int BACKGROUND = 0xFF101010;
    private static final int RED = 0xFFFF0000;

    private final MasonPaint.Surface surface = MasonPaint.Surface.raster(SIZE, SIZE);
    private final Canvas canvas = surface.canvas();

    private int countPainted(int x0, int y0, int x1, int y1) {
        int painted = 0;
        for (int y = y0; y < y1; y++) {
            for (int x = x0; x < x1; x++) {
                if (surface.colorAt(x, y) != BACKGROUND) {
                    painted++;
                }
            }
        }
        return painted;
    }

    private void clear() {
        canvas.clear(BACKGROUND);
    }

    @Test
    void fillRectPaintsExactlyItsRectangle() {
        clear();
        MPainter.fillRect(canvas, 10, 10, 20, 20, RED);

        assertEquals(RED, surface.colorAt(20, 20), "the interior takes the fill color");
        assertEquals(BACKGROUND, surface.colorAt(5, 5), "outside stays untouched");
        assertEquals(BACKGROUND, surface.colorAt(35, 20), "the fill stops at its right edge");
    }

    @Test
    void roundedCornersActuallyRound() {
        clear();
        MPainter.fillRoundedRect(canvas, 10, 10, 40, 40, 12, RED);

        assertEquals(RED, surface.colorAt(30, 30), "the body is solid");
        assertEquals(BACKGROUND, surface.colorAt(11, 11),
                "the corner pixel sits outside the radius and must stay background");
    }

    @Test
    void strokeRectPaintsTheEdgeAndLeavesTheInteriorOpen() {
        clear();
        MPainter.strokeRect(canvas, 10, 10, 40, 40, RED, 2);

        assertTrue(countPainted(8, 28, 13, 33) > 0, "the left edge carries the stroke");
        assertEquals(BACKGROUND, surface.colorAt(30, 30), "a stroke must not fill");
    }

    @Test
    void aPanelRendersOpaquelyWithinItsBounds() {
        clear();
        MPainter.panel(canvas, 8, 8, 48, 48);

        assertTrue(countPainted(16, 16, 48, 48) > 500,
                "the stone panel must actually cover its area");
        assertEquals(0, countPainted(0, 0, SIZE, 7), "and stay inside its bounds");
    }

    @Test
    void textRendersHeadlesslyWithTheGamesOwnTypeface() throws Exception {
        clear();
        Typeface typeface;
        try (InputStream in = MPainterRasterTest.class.getResourceAsStream("/fonts/Minecraft.ttf")) {
            assertNotNull(in, "the test font must exist");
            typeface = Typeface.makeFromData(in.readAllBytes());
        }
        assertNotNull(typeface, "the bundled font must decode");

        try (Font font = new Font(typeface, 20f)) {
            MPainter.drawString(canvas, "SB", 8, 40, font, RED);
        }

        assertTrue(countPainted(4, 16, 60, 48) > 15,
                "glyphs must leave visible pixels — headless text rendering works");
    }

    @Test
    void measureWidthGrowsWithTheText() throws Exception {
        Typeface typeface;
        try (InputStream in = MPainterRasterTest.class.getResourceAsStream("/fonts/Minecraft.ttf")) {
            assertNotNull(in);
            typeface = Typeface.makeFromData(in.readAllBytes());
        }
        try (Font font = new Font(typeface, 16f)) {
            float shortText = MPainter.measureWidth(font, "hi");
            float longText = MPainter.measureWidth(font, "a considerably longer label");
            assertTrue(shortText > 0);
            assertTrue(longText > shortText, "layout code sizes buttons off this measurement");
        }
    }

    /** The bundled font has no U+2212; drawn straight it would be the box of a missing glyph. */
    @Test
    void charactersTheFontLacksAreDrawnAndMeasuredAsTheirStandIns() throws Exception {
        try (InputStream in = MPainterRasterTest.class.getResourceAsStream("/fonts/Minecraft.ttf");
             Font font = new Font(Typeface.makeFromData(in.readAllBytes()), 24f)) {
            clear();
            MPainter.drawString(canvas, "-", 8f, 32f, font, RED);
            byte[] hyphen = surface.readPixels();
            assertTrue(countPainted(0, 0, SIZE, SIZE) > 0);
            clear();
            MPainter.drawString(canvas, "\u2212", 8f, 32f, font, RED);
            assertArrayEquals(hyphen, surface.readPixels());
            assertEquals(MPainter.measureWidth(font, "-2"), MPainter.measureWidth(font, "\u22122"), 0.001f,
                    "centred labels rely on the measured width being the drawn width");
        }
    }
}
