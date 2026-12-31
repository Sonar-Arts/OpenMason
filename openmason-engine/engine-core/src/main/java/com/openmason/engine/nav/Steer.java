package com.openmason.engine.nav;

import com.openmason.engine.abi.NavAbi;

/**
 * The steering math a {@link GroundAgent} turns with, for host code that turns a body itself (facing
 * a target while standing, a flyer's heading). Models face -Z (the Open Mason standard, {@link
 * com.openmason.engine.model.ModelFacing}): there is no per-model yaw offset.
 */
public final class Steer {

    private Steer() {
    }

    /**
     * The yaw (degrees, JOML {@code rotateY}) that turns a model's front (-Z) onto the horizontal
     * direction (dirX, dirZ): {@code degrees(atan2(dirX, dirZ)) + 180}, not wrapped. Same value as
     * {@link com.openmason.engine.model.ModelFacing#yawToward}, computed natively ({@code cn_steer_yaw_for}).
     */
    public static float yawFor(float dirX, float dirZ) {
        return NavAbi.cn_steer_yaw_for(dirX, dirZ);
    }

    /** {@code yaw} turned toward {@code targetYaw} along the shortest arc by at most {@code maxStep} degrees. */
    public static float turn(float yaw, float targetYaw, float maxStep) {
        return NavAbi.cn_steer_turn(yaw, targetYaw, maxStep);
    }

    /** Degrees left to turn from {@code yaw} to {@code targetYaw} along the shortest arc (&gt;= 0). */
    public static float yawError(float yaw, float targetYaw) {
        return NavAbi.cn_steer_yaw_error(yaw, targetYaw);
    }
}
