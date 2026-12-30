package com.openmason.engine.loop;

import org.junit.jupiter.api.Test;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertFalse;
import static org.junit.jupiter.api.Assertions.assertThrows;
import static org.junit.jupiter.api.Assertions.assertTrue;

/** That the binding of {@code mfs_*} hands things over right; the rules are ctest {@code input}'s. */
class FixedStepTest {

    @Test
    void ticksComeOutAndAStallIsDropped() {
        FixedStep step = new FixedStep(50, 2);
        assertEquals(0, step.advance(1000));
        assertEquals(0, step.advance(1060));
        assertTrue(step.consumeTick());
        assertFalse(step.consumeTick() || step.hasPendingTick());
        assertEquals(3, step.advance(1300)); // 250 wait, 100 may
        assertTrue(step.consumeTick() && step.hasPendingTick());
        step.reset(2000);
        assertFalse(step.consumeTick());
        assertThrows(IllegalArgumentException.class, () -> new FixedStep(0, 2));
    }
}
