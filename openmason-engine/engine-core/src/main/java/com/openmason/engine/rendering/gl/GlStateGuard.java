package com.openmason.engine.rendering.gl;

import com.openmason.engine.abi.GlStateAbi;
import com.openmason.engine.cenda.NativeApi;

/**
 * The native passes' GL state guard: the FFM binding of {@code mason/gl_state.h} ({@code mgs_*}). With it on, every
 * native pass reads the GL state back at both ends and reports what it left changed beyond its contract. It stalls the
 * driver: for debugging and tests.
 *
 * <p>{@code -Dopenmason.gl.stateguard=true} turns it on once GL is loaded, next to the guard over the host's own passes
 * ({@link com.openmason.engine.rendering.frame.FrameGraph}, which logs both).
 */
public final class GlStateGuard {

    /** {@code -Dopenmason.gl.stateguard=true}. */
    public static final boolean ENABLED = Boolean.getBoolean("openmason.gl.stateguard");

    private static final NativeApi API = GlStateAbi.API;

    private GlStateGuard() {
    }

    /** On or off, from the next native pass. GL thread, as every call here. */
    public static void enable(boolean on) {
        API.require();
        GlStateAbi.mgs_guard(on ? 1 : 0);
    }

    /** Native passes checked since the library loaded. */
    public static long checked() {
        API.require();
        return GlStateAbi.mgs_checked();
    }

    /** What native passes left changed since the last call, one line per pass; empty when nothing. */
    public static String report() {
        API.require();
        return NativeApi.text(GlStateAbi.mgs_report());
    }
}
