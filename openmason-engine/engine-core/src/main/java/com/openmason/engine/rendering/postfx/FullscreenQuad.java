package com.openmason.engine.rendering.postfx;

import com.openmason.engine.abi.PostAbi;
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
        triangle = MasonPost.made(PostAbi.mpo_triangle_create());
    }

    /** Draws it with the bound program and the current blend and depth state. */
    public void draw() {
        PostAbi.mpo_triangle_draw(triangle);
    }

    public void cleanup() {
        PostAbi.mpo_triangle_destroy(triangle);
        triangle = MemorySegment.NULL;
    }
}
