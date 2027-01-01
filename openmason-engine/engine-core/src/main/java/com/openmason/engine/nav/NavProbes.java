package com.openmason.engine.nav;

import com.openmason.engine.abi.NavAbi;
import com.openmason.engine.physics.PhysicsWorld;

/**
 * Small local questions about one column or one box, answered from the physics cache — for behaviours
 * that need to know about the ground, water or air right here, not where to go. A cell BLOCKS when
 * its shape is in the mask and fills the cell to its top. Unloaded cells read as the physics world's
 * unloaded shape. Positions in and heights out are doubles in the PHYSICS world's frame
 * ({@link PhysicsWorld#setOrigin}). Owner thread of the physics world.
 */
public final class NavProbes {

    private NavProbes() {
    }

    /**
     * Top of the first blocking cell with a non-blocking cell above it, scanning down from
     * {@code floor(startY) + scanUp} to {@code floor(startY) - scanDown} in the column at (x, z), or
     * {@link Double#NEGATIVE_INFINITY}.
     */
    public static double groundLevel(PhysicsWorld physics, double x, double z, double startY, int scanUp,
                                     int scanDown, int mask) {
        CendaNav.requireAvailable();
        return NavAbi.cn_probe_ground_level(physics.nativeHandle(), x, z, startY, scanUp,
            scanDown, mask);
    }

    /**
     * One above the highest cell holding a fluid in {@code fluidMask}, from {@code floor(y) + scanUp}
     * down to {@code floor(y) - scanDown} in the column at (x, z), or {@link Double#NEGATIVE_INFINITY}.
     */
    public static double fluidTop(PhysicsWorld physics, double x, double y, double z, int scanUp, int scanDown,
                                  int fluidMask) {
        CendaNav.requireAvailable();
        return NavAbi.cn_probe_fluid_top(physics.nativeHandle(), x, y, z, scanUp, scanDown,
            fluidMask);
    }

    /** Whether no blocking cell touches the cube of half extent {@code radius} around (x, y, z). */
    public static boolean isClear(PhysicsWorld physics, double x, double y, double z, float radius, int mask) {
        CendaNav.requireAvailable();
        return NavAbi.cn_probe_clear(physics.nativeHandle(), x, y, z, radius, mask) != 0;
    }

    /**
     * One above the highest blocking cell within {@code range} of {@code floor(fromY)} in the column,
     * or {@link Double#NEGATIVE_INFINITY}.
     */
    public static double columnPeak(PhysicsWorld physics, double x, double z, double fromY, int range, int mask) {
        CendaNav.requireAvailable();
        return NavAbi.cn_probe_column_peak(physics.nativeHandle(), x, z, fromY, range, mask);
    }
}
