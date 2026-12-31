package com.openmason.engine.nav;

import com.openmason.engine.abi.NavAbi.cn_steering_desc;

/**
 * How a body steers ({@code cn_steering_desc}): turn rate, hop and stroke rules, and the obstacle
 * probe's geometry. Host tuning, as everything else here. The body's model faces -Z, the Open Mason
 * standard: there is no yaw offset ({@code CN_ABI_VERSION} 5, see {@link Steer#yawFor}).
 *
 * @param rotationSpeed      turn rate, degrees per second
 * @param hopBoostSpeed      horizontal speed mid-hop (&lt;= 0: no boost)
 * @param hopDuration        hop boost safety cap in seconds (it ends on landing)
 * @param jumpCooldown       seconds between jumps
 * @param swimStrokeCooldown seconds between swim strokes
 * @param obstacleLookAhead  the obstacle probe's gap past the body's leading edge
 * @param footProbeLift      the probe's height above the feet
 * @param maxShoreProbeCells how far up a shore is measured from water
 * @param collideMask        shape categories the obstacle probe treats as solid
 * @param stepHeight         the body's own auto-step: at a full block or more, a one-block obstacle
 *                           is stepped, never hopped
 */
public record SteeringDesc(
        float rotationSpeed,
        float hopBoostSpeed,
        float hopDuration,
        float jumpCooldown,
        float swimStrokeCooldown,
        float obstacleLookAhead,
        float footProbeLift,
        int maxShoreProbeCells,
        int collideMask,
        float stepHeight) {

    /** A body with the usual half-block step. */
    public SteeringDesc(float rotationSpeed, float hopBoostSpeed, float hopDuration, float jumpCooldown,
                        float swimStrokeCooldown, float obstacleLookAhead, float footProbeLift,
                        int maxShoreProbeCells, int collideMask) {
        this(rotationSpeed, hopBoostSpeed, hopDuration, jumpCooldown, swimStrokeCooldown, obstacleLookAhead,
            footProbeLift, maxShoreProbeCells, collideMask, 0.5f);
    }

    void write(java.lang.foreign.MemorySegment s) {
        cn_steering_desc.set_rotation_speed(s, rotationSpeed);
        cn_steering_desc.set_hop_boost_speed(s, hopBoostSpeed);
        cn_steering_desc.set_hop_duration(s, hopDuration);
        cn_steering_desc.set_jump_cooldown(s, jumpCooldown);
        cn_steering_desc.set_swim_stroke_cooldown(s, swimStrokeCooldown);
        cn_steering_desc.set_obstacle_look_ahead(s, obstacleLookAhead);
        cn_steering_desc.set_foot_probe_lift(s, footProbeLift);
        cn_steering_desc.set_max_shore_probe_cells(s, maxShoreProbeCells);
        cn_steering_desc.set_collide_mask(s, collideMask);
        cn_steering_desc.set_step_height(s, stepHeight);
    }
}
