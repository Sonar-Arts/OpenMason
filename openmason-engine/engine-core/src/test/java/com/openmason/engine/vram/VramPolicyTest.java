package com.openmason.engine.vram;

import com.openmason.engine.vram.VramPolicy.Pool;
import org.junit.jupiter.api.Test;

import static org.junit.jupiter.api.Assertions.*;

/** The binding of the native VRAM policy (its numbers are pinned by {@code vram_test.cpp}). */
class VramPolicyTest {

    private static final long GIB = 1L << 30;

    @Test
    void everyFieldOfAnArenaArrives() {
        assertEquals(new VramArenaPolicy(2 << 20, 64 << 10, 1.5, 0.125, 4, 0.4, true), VramPolicy.arena(Pool.CUBE_MESH));
        assertEquals(new VramArenaPolicy(128 << 10, 48 << 10, 1.5, 0.125, 4, 0.4, true), VramPolicy.arena(Pool.LOD_TERRAIN));
        assertEquals(new VramArenaPolicy(640 << 10, 48 << 10, 1.75, 0.25, 4, 0, false), VramPolicy.plainArena());
        assertThrows(IllegalArgumentException.class, () -> VramPolicy.arena(Pool.STAGING), "a ring, not an arena");
    }

    @Test
    void budgetsFollowTheCard() {
        VramPolicy.Budget eight = VramPolicy.budgetFor(8 * GIB);
        assertEquals(6 * GIB, eight.deviceBytes());
        assertEquals((long) (6 * GIB * 0.35), eight.poolBytes()[Pool.CUBE_MESH.ordinal()]);
        assertEquals(8 << 20, eight.poolBytes()[Pool.STAGING.ordinal()]);
        assertArrayEquals(VramPolicy.budgetFor(6 * GIB).poolBytes(), VramPolicy.budgetFor(0).poolBytes(),
                "an unknown card counts as the 6 GiB minimum");
    }

    @Test
    void pressureIsTrackedMemoryOverTheSoftBudget() {
        var tracker = com.openmason.engine.diagnostics.GpuMemoryTracker.getInstance();
        double before = VramPolicy.pressure();
        tracker.track(com.openmason.engine.diagnostics.GpuMemoryTracker.Category.CHUNK_MESH, GIB);
        try {
            assertEquals((double) GIB / VramPolicy.budget().softBytes(), VramPolicy.pressure() - before, 1e-9);
        } finally {
            tracker.untrack(com.openmason.engine.diagnostics.GpuMemoryTracker.Category.CHUNK_MESH, GIB);
        }
    }
}
