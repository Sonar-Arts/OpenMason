package com.openmason.engine.ui.masonry;

import com.openmason.engine.ui.rendering.MasonryBackend;
import com.openmason.engine.ui.paint.Canvas;

/**
 * What a screen paints with: the {@link Canvas} of the frame in progress and the {@link MFonts} it shares.
 *
 * One instance per screen. What a frame does to GL state is the {@link MasonryBackend}'s: call
 * {@link #beginFrame} to begin a paint and {@link #endFrame} to flush it.
 */
public final class MasonryUI {

    private final MasonryBackend backend;
    private final MFonts fonts;

    private boolean frameActive;

    public MasonryUI(MasonryBackend backend) {
        this.backend = backend;
        this.fonts = new MFonts(backend);
    }

    public boolean isAvailable() {
        return backend != null && backend.isAvailable();
    }

    public MasonryBackend backend() {
        return backend;
    }

    public MFonts fonts() {
        return fonts;
    }

    public Canvas canvas() {
        return backend != null ? backend.getCanvas() : null;
    }

    /**
     * Begin a paint frame. Idempotent guard against nested begins.
     * @return false if the backend isn't ready (caller should skip rendering)
     */
    public boolean beginFrame(int width, int height, float pixelRatio) {
        if (!isAvailable() || frameActive) return false;
        backend.beginFrame(width, height, pixelRatio);
        frameActive = true;
        return true;
    }

    public void endFrame() {
        if (!frameActive) return;
        backend.endFrame();
        frameActive = false;
    }

    public void dispose() {
        fonts.dispose();
    }
}
