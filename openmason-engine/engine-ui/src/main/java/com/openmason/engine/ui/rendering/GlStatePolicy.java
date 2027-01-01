package com.openmason.engine.ui.rendering;

/** What a paint does to the GL state its neighbours rely on once it ends. */
public enum GlStatePolicy {
    /**
     * The state before the paint is there again afterwards ({@link GlStateSnapshot} says what that covers).
     * Use when someone else owns the pass, such as a preview rendered between viewport passes. Never touches
     * framebuffer 0 unless it was bound before.
     */
    RESTORE,
    /**
     * Reset to the baseline the game's renderers were written against, with the target's own framebuffer
     * bound: no program, buffers, textures or samplers, straight alpha blending, no tests. This is the
     * historical Stonebreak behaviour: the world pass after the UI assumes it.
     */
    RESET_TO_BASELINE
}
