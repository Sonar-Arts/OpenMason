package com.openmason.engine.ui.rendering;

import com.openmason.engine.ui.paint.Canvas;
import com.openmason.engine.ui.paint.MasonPaint;

/**
 * Paints with Skia into a {@link UiRenderTarget} on the current GL context. One renderer per GL
 * context: it owns the Skia {@link DirectContext} and a surface wrapping the target's
 * framebuffer, rebuilt only when the framebuffer, size or origin changes.
 *
 * <p><b>Frame order.</b> {@link #begin} captures GL state (RESTORE policy), resyncs Skia with
 * the real GL state and returns the canvas; draws follow; {@link #end} flushes and submits,
 * then restores the captured state or resets to the baseline with the target's framebuffer
 * bound. Neither clears: clearing is the caller's first draw.
 *
 * <p><b>Exceptions.</b> {@code end} must run even when drawing throws ({@code try/finally}),
 * so GL state is never left in Skia's hands. {@code begin} throws before touching GL when the
 * renderer is not initialized or a paint is already open.
 *
 * <p><b>Context loss.</b> After the GL context is destroyed, call {@link #abandon()} (Skia
 * must not free GPU objects through a dead context), then {@link #init()} on the new context.
 * All calls belong on the GL thread.
 */
public final class SkiaGlRenderer implements AutoCloseable {

    private MasonPaint.GlContext context;
    private MasonPaint.Surface surface;
    private UiRenderTarget surfaceTarget;
    private UiRenderTarget painting;
    private GlStateSnapshot saved;

    /**
     * Creates the Skia context for the current GL context. Idempotent. Skia configures GL while
     * it sets up (it disabled a caller's depth test in testing), so the caller's state is put
     * back afterwards.
     */
    public void init() {
        if (context == null) {
            GlStateSnapshot state = GlStateSnapshot.capture();
            try {
                context = MasonPaint.GlContext.current();
            } finally {
                state.restore();
            }
        }
    }

    public boolean isInitialized() {
        return context != null;
    }

    public boolean isPainting() {
        return painting != null;
    }

    public Canvas begin(UiRenderTarget target) {
        if (context == null) {
            throw new IllegalStateException("SkiaGlRenderer not initialized");
        }
        if (painting != null) {
            throw new IllegalStateException("begin() while a paint is open");
        }
        saved = target.policy() == GlStatePolicy.RESTORE ? GlStateSnapshot.capture() : null;
        if (!target.sameSurface(surfaceTarget)) {
            rebuildSurface(target);
        }
        painting = target;
        context.reset();
        GlTextureImages.beginGpuFrame(context);
        return surface.canvas();
    }

    public void end() {
        if (painting == null) {
            return;
        }
        UiRenderTarget target = painting;
        painting = null;
        try {
            surface.flush();
            GlTextureImages.endGpuFrame();
            context.reset();
        } finally {
            if (saved != null) {
                saved.restore();
                saved = null;
            } else {
                GlBaseline.reset(target.framebufferId(), target.width(), target.height());
            }
        }
    }

    /** Drops the surface (e.g. the target's framebuffer is about to be deleted). */
    public void releaseSurface() {
        if (painting != null) {
            throw new IllegalStateException("releaseSurface() while painting");
        }
        if (surface != null) {
            GlStateSnapshot state = GlStateSnapshot.capture();
            try {
                disposeSurface();
            } finally {
                state.restore();
            }
        }
    }

    /** The GL context is gone: forget GPU objects without freeing them through it. */
    public void abandon() {
        if (painting != null) {
            GlTextureImages.endGpuFrame();
        }
        painting = null;
        saved = null;
        if (context != null) {
            context.abandon();
        }
        surface = null;
        surfaceTarget = null;
        context = null;
    }

    /** Frees Skia's GPU objects through the current context; the caller's GL state survives. */
    @Override
    public void close() {
        if (context == null && surface == null) {
            return;
        }
        GlStateSnapshot state = GlStateSnapshot.capture();
        try {
            disposeSurface();
            if (context != null) {
                context.close();
                context = null;
            }
        } finally {
            state.restore();
        }
    }

    private void rebuildSurface(UiRenderTarget target) {
        disposeSurface();
        surface = context.wrap(target.width(), target.height(), target.framebufferId(),
                target.origin() == UiRenderTarget.Origin.TOP_LEFT);
        surfaceTarget = target;
    }

    private void disposeSurface() {
        if (surface != null) {
            surface.close();
            surface = null;
        }
        surfaceTarget = null;
    }
}
