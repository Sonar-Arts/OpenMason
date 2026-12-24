package com.openmason.engine.voxel.terrain;

import com.openmason.engine.rendering.gl.GlStateGuard;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertTrue;

/**
 * Runs a GL test with the native state guard on: {@link #start} once the context is current, {@link #stop} before it
 * goes, and the assertion after the test has cleaned up.
 */
public final class NativePassCheck {

    private final long before = GlStateGuard.checked();
    private long checked;
    private String left = "";

    private NativePassCheck() {
    }

    public static NativePassCheck start() {
        GlStateGuard.report();
        GlStateGuard.enable(true);
        return new NativePassCheck();
    }

    public NativePassCheck stop() {
        GlStateGuard.enable(GlStateGuard.ENABLED);
        checked = GlStateGuard.checked() - before;
        left = GlStateGuard.report();
        return this;
    }

    /** After {@link #stop}: native passes ran, and none left anything changed beyond its contract. */
    public void assertClean() {
        assertNothingLeft();
        assertTrue(checked > 0, "no native pass was checked");
    }

    /** {@link #assertClean} for a class of which only some tests run native passes: those say {@link #assertRan}. */
    public void assertNothingLeft() {
        assertEquals("", left, "GL state native passes left changed");
    }

    /** At least one native pass has been checked so far. */
    public void assertRan() {
        assertTrue(GlStateGuard.checked() > before, "no native pass was checked");
    }
}
