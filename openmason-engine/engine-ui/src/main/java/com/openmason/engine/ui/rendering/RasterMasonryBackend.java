package com.openmason.engine.ui.rendering;

import com.openmason.engine.ui.paint.Canvas;
import com.openmason.engine.ui.paint.MasonPaint;
import com.openmason.engine.ui.paint.Typeface;

/**
 * Masonry on the CPU: the raster reference path. Same widget code, Skia's software rasterizer,
 * no GL context. Used by headless tests (pixel assertions and GPU parity checks) and by editor
 * previews that upload pixels with {@code glTexSubImage2D}, the path that does not flicker in
 * popped-out ImGui windows on Mesa/XWayland.
 *
 * <p>Pixels are 8-bit premultiplied, stored top-down with {@link #rowBytes()} per row, in Skia's
 * native N32 order ({@link #isBgra()}: BGRA on little-endian machines) and untagged, exactly the
 * surface every Masonry raster baseline was recorded on. Skia's CPU rasterizer does not produce
 * bit-identical anti-aliasing for RGBA and BGRA surfaces, so the format is part of the contract;
 * uploads pass {@code GL_BGRA} when {@link #isBgra()}. The canvas persists between frames
 * (nothing is cleared implicitly) and is usable outside {@code beginFrame}/{@code endFrame} once
 * allocated.
 */
public final class RasterMasonryBackend extends MasonryBackend {

    private final Typeface typeface;
    private final boolean ownsTypeface;
    private MasonPaint.Surface surface;
    private int frameDepth;

    /** @param ownsTypeface close {@code typeface} on {@link #dispose()} */
    public RasterMasonryBackend(Typeface typeface, boolean ownsTypeface) {
        this.typeface = typeface;
        this.ownsTypeface = ownsTypeface;
    }

    /** Allocated at {@code width x height} right away. */
    public RasterMasonryBackend(int width, int height, Typeface typeface, boolean ownsTypeface) {
        this(typeface, ownsTypeface);
        allocate(width, height);
    }

    @Override
    public void beginFrame(int newWidth, int newHeight, float pixelRatio) {
        if (frameDepth == 0 && newWidth > 0 && newHeight > 0 && (newWidth != width() || newHeight != height())) {
            allocate(newWidth, newHeight);
        }
        if (surface != null) {
            frameDepth++;
        }
    }

    @Override
    public void endFrame() {
        if (frameDepth > 0) {
            frameDepth--;
            if (frameDepth == 0) {
                GlTextureImages.endRasterFrame();
            }
        }
    }

    @Override
    public Canvas getCanvas() {
        if (surface == null) {
            throw new IllegalStateException("Raster backend has no surface yet");
        }
        return surface.canvas();
    }

    @Override
    public boolean isAvailable() {
        return surface != null;
    }

    @Override
    public Typeface typeface() {
        return typeface;
    }

    public int width() {
        return surface == null ? 0 : surface.width();
    }

    public int height() {
        return surface == null ? 0 : surface.height();
    }

    /** Unpremultiplied ARGB of one pixel (for assertions). */
    public int colorAt(int x, int y) {
        return surface.colorAt(x, y);
    }

    /** True when pixels are stored B, G, R, A (Skia N32 on little-endian); else R, G, B, A. */
    public boolean isBgra() {
        return surface.isBgra();
    }

    /** Premultiplied pixels, top-down, packed as {@code 0xRRGGBBAA} whatever the storage order. */
    public int[] premultipliedRgba() {
        return surface.premultipliedRgba();
    }

    /** Native address of the pixels, valid until the next resize or {@link #dispose()}. */
    public long pixelAddress() {
        return surface.pixelAddress();
    }

    public int rowBytes() {
        return surface.rowBytes();
    }

    @Override
    public void dispose() {
        release();
        if (ownsTypeface && typeface != null) {
            typeface.close();
        }
    }

    private void allocate(int w, int h) {
        release();
        surface = MasonPaint.Surface.raster(w, h);
    }

    private void release() {
        frameDepth = 0;
        if (surface != null) {
            surface.close();
            surface = null;
        }
    }
}
