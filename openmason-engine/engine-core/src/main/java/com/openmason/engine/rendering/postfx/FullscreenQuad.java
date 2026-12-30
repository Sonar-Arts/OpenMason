package com.openmason.engine.rendering.postfx;

import com.openmason.engine.cenda.NativeApi;
import com.openmason.engine.rendering.CendaRender;

import java.lang.foreign.MemorySegment;

/**
 * One oversized triangle that covers the screen ({@code mpo_triangle}), for passes with {@code /shaders/postfx/fullscreen.vert}.
 */
public class FullscreenQuad {

    private MemorySegment triangle;

    public FullscreenQuad() {
        MasonPost.API.require();
        CendaRender.requireGl();
        try {
            triangle = MasonPost.made((MemorySegment) MasonPost.TRIANGLE_CREATE.invokeExact());
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** Draws it with the bound program and the current blend and depth state. */
    public void draw() {
        try {
            MasonPost.TRIANGLE_DRAW.invokeExact(triangle);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    public void cleanup() {
        try {
            MasonPost.TRIANGLE_DESTROY.invokeExact(triangle);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
        triangle = MemorySegment.NULL;
    }
}
