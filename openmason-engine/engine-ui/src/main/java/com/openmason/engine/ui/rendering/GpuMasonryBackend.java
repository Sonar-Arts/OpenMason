package com.openmason.engine.ui.rendering;

import com.openmason.engine.ui.paint.Canvas;
import com.openmason.engine.ui.paint.MasonPaint;
import com.openmason.engine.ui.paint.Typeface;
import com.openmason.engine.util.EngineProperties;

/**
 * Paints on the GPU, in a {@link UiRenderTarget}: the game window or an offscreen framebuffer. Frames, and
 * what they do to GL state, are native (mason/paint.h, {@code mp_gl_frame}); a frame clears nothing. The
 * target is set by the host each frame or once ({@link #setTarget}); {@link #beginFrame(int, int, float)}
 * keeps the current target and adopts the new size, which is how the game window follows resizes. After the
 * GL context is gone call {@link #abandonContext}, then {@link #initialize} on the new one. GL thread only.
 *
 * <p>Not final: Stonebreak's {@code SkijaUIBackend} adds its menu assets on top, and headless
 * tests substitute a raster canvas by overriding {@link #getCanvas()}/{@link #isAvailable()}.
 */
public class GpuMasonryBackend extends MasonryBackend {

    /** {@code -Dopenmason.skia.debug=true} prints the samplers and textures a paint leaves bound. */
    private static final boolean REPORT = EngineProperties.flag("skia.debug");

    private MasonPaint.GlContext context;
    private MasonPaint.GlFrame frame;
    private UiRenderTarget target;
    private Typeface typeface;
    private int frameDepth;
    private Canvas currentCanvas;

    /** Creates the Skia context on the current GL context and sets the initial target. */
    public void initialize(UiRenderTarget initialTarget) {
        if (context == null) {
            context = MasonPaint.GlContext.current(REPORT);
            frame = context.frame();
        }
        this.target = initialTarget;
    }

    /** Draw the next frames into {@code newTarget}. Not allowed while a frame is open. */
    public void setTarget(UiRenderTarget newTarget) {
        if (frameDepth > 0) {
            throw new IllegalStateException("setTarget() inside a frame");
        }
        this.target = newTarget;
    }

    public UiRenderTarget target() {
        return target;
    }

    /** Takes ownership of {@code face}; the previous one is closed. */
    protected void setTypeface(Typeface face) {
        if (typeface != null && typeface != face) {
            typeface.close();
        }
        typeface = face;
    }

    @Override
    public Typeface typeface() {
        return typeface;
    }

    @Override
    public void beginFrame(int width, int height, float pixelRatio) {
        if (context == null || target == null) {
            return;
        }
        if (frameDepth == 0 && width > 0 && height > 0
                && (width != target.width() || height != target.height() || pixelRatio != target.pixelRatio())) {
            target = target.withSize(width, height, pixelRatio);
        }
        beginFrame();
    }

    /** Opens a frame on the current target. */
    public void beginFrame() {
        if (context == null || target == null) {
            return;
        }
        frameDepth++;
        if (frameDepth == 1) {
            try {
                currentCanvas = frame.begin(target.framebufferId(), target.width(), target.height(),
                    target.origin() == UiRenderTarget.Origin.TOP_LEFT, target.policy() == GlStatePolicy.RESTORE);
            } catch (RuntimeException e) {
                frameDepth = 0;
                throw e;
            }
        }
    }

    @Override
    public void endFrame() {
        if (frameDepth == 0) {
            return;
        }
        frameDepth--;
        if (frameDepth == 0) {
            currentCanvas = null;
            frame.end();
        }
    }

    /** Resize only: the next frame paints at this size. */
    public void resize(int width, int height) {
        if (target != null && width > 0 && height > 0 && frameDepth == 0) {
            target = target.withSize(width, height, target.pixelRatio());
        }
    }

    @Override
    public boolean isAvailable() {
        return context != null;
    }

    @Override
    public Canvas getCanvas() {
        if (frameDepth == 0 || currentCanvas == null) {
            throw new IllegalStateException("No active Skija frame");
        }
        return currentCanvas;
    }

    /** The target's framebuffer is about to be deleted or recreated. */
    public void releaseTargetSurface() {
        if (frameDepth > 0) {
            throw new IllegalStateException("releaseTargetSurface() inside a frame");
        }
        if (context != null) {
            frame.close();
            frame = context.frame();
        }
    }

    /** The GL context was lost; call {@link #initialize} again on the new one. */
    public void abandonContext() {
        frameDepth = 0;
        currentCanvas = null;
        if (context != null) {
            context.abandon();
            release();
        }
    }

    @Override
    public void dispose() {
        frameDepth = 0;
        currentCanvas = null;
        setTypeface(null);
        if (context != null) {
            release();
        }
    }

    private void release() {
        frame.close();
        context.close();
        frame = null;
        context = null;
    }
}
