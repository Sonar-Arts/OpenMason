package com.openmason.engine.ui.rendering;

import com.openmason.engine.ui.abi.PaintAbi;
import com.openmason.engine.ui.paint.MasonPaint;

import java.lang.foreign.MemorySegment;

/**
 * The GL state around work that others must not notice (mason/paint.h, {@code mp_gl_state}): program, vertex
 * array and buffers, framebuffers, viewport and scissor, capabilities, blending, depth, stencil, masks,
 * polygon mode, clear colour, pixel store, and the 2D texture and sampler of units 0 to 15.
 *
 * <p>Capture and {@link #restore} on the thread that owns the GL context, the latter in a {@code finally}.
 */
public final class GlStateSnapshot {

    private MemorySegment state;

    private GlStateSnapshot(MemorySegment state) {
        this.state = state;
    }

    public static GlStateSnapshot capture() {
        MemorySegment s = PaintAbi.mp_gl_state_keep();
        if (s.equals(MemorySegment.NULL)) { // the first GL work of the library
            MasonPaint.loadGl();
            s = PaintAbi.mp_gl_state_keep();
        }
        return new GlStateSnapshot(s);
    }

    /** Puts it back, once. */
    public void restore() {
        MemorySegment s = state;
        state = MemorySegment.NULL;
        PaintAbi.mp_gl_state_restore(s);
    }
}
