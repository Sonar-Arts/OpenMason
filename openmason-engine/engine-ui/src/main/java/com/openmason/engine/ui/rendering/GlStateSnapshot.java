package com.openmason.engine.ui.rendering;

import com.openmason.engine.ui.paint.MasonPaint;

import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;
import java.lang.invoke.MethodHandle;

/**
 * The GL state around work that others must not notice (mason/paint.h, {@code mp_gl_state}): program, vertex
 * array and buffers, framebuffers, viewport and scissor, capabilities, blending, depth, stencil, masks,
 * polygon mode, clear colour, pixel store, and the 2D texture and sampler of units 0 to 15.
 *
 * <p>Capture and {@link #restore} on the thread that owns the GL context, the latter in a {@code finally}.
 */
public final class GlStateSnapshot {

    private static final MethodHandle KEEP = MasonPaint.function("mp_gl_state_keep", ValueLayout.ADDRESS);
    private static final MethodHandle RESTORE = MasonPaint.function("mp_gl_state_restore", null, ValueLayout.ADDRESS);

    private MemorySegment state;

    private GlStateSnapshot(MemorySegment state) {
        this.state = state;
    }

    public static GlStateSnapshot capture() {
        MemorySegment s = keep();
        if (s.equals(MemorySegment.NULL)) { // the first GL work of the library
            MasonPaint.loadGl();
            s = keep();
        }
        return new GlStateSnapshot(s);
    }

    private static MemorySegment keep() {
        try {
            return (MemorySegment) KEEP.invokeExact();
        } catch (Throwable t) {
            throw new IllegalStateException(t);
        }
    }

    /** Puts it back, once. */
    public void restore() {
        MemorySegment s = state;
        state = MemorySegment.NULL;
        try {
            RESTORE.invokeExact(s);
        } catch (Throwable t) {
            throw new IllegalStateException(t);
        }
    }
}
