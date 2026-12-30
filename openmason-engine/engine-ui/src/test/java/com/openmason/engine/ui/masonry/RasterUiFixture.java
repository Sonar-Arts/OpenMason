package com.openmason.engine.ui.masonry;

import com.openmason.engine.ui.paint.Canvas;
import com.openmason.engine.ui.paint.MasonPaint;

/** A cleared raster canvas and what was painted on it. */
final class RasterUiFixture {

    static final int BACKGROUND = 0xFF101010;

    final MasonPaint.Surface bitmap;
    final Canvas canvas;

    RasterUiFixture(int width, int height) {
        bitmap = MasonPaint.Surface.raster(width, height);
        canvas = bitmap.canvas();
        canvas.clear(BACKGROUND);
    }

    /** Pixels in the region that differ from the cleared background. */
    int countPainted(int x0, int y0, int x1, int y1) {
        return (x1 - x0) * (y1 - y0) - countExactly(BACKGROUND, x0, y0, x1, y1);
    }

    /** Pixels in the region coloured exactly {@code color} (probe interiors: antialiasing blends edges). */
    int countExactly(int color, int x0, int y0, int x1, int y1) {
        int count = 0;
        for (int y = y0; y < y1; y++) {
            for (int x = x0; x < x1; x++) {
                if (bitmap.colorAt(x, y) == color) count++;
            }
        }
        return count;
    }

    /** Pixels in the region where this fixture and {@code other} disagree. */
    int diff(RasterUiFixture other, int x0, int y0, int x1, int y1) {
        int differing = 0;
        for (int y = y0; y < y1; y++) {
            for (int x = x0; x < x1; x++) {
                if (bitmap.colorAt(x, y) != other.bitmap.colorAt(x, y)) differing++;
            }
        }
        return differing;
    }
}
