package com.openmason.engine.nav;

import com.openmason.engine.abi.NavAbi.cn_ground_agent_desc;

/**
 * Everything that tunes a {@link GroundAgent} ({@code cn_ground_agent_desc}). The engine has no
 * numbers of its own: the host passes its profile, its search limits and every radius and back-off
 * (steering has its own, {@link SteeringDesc}).
 *
 * @param profile               how the body moves (routes are planned with it)
 * @param limits                bounds on each search
 * @param snapDown              a search's start/goal snap onto a standable cell this far down ...
 * @param snapUp                ... and up
 * @param repathInterval        minimum seconds between searches
 * @param noPathRetry           back-off after a search found nothing
 * @param saturatedRetry        back-off when the service refused
 * @param goalDrift             goal movement that invalidates a route
 * @param waypointRadius        horizontal distance that passes a waypoint
 * @param waypointVerticalSlack vertical slack when passing one
 * @param stuckSpeed            below this speed (blocks/s) a following body is not moving
 * @param stuckSeconds          ... for this long, and it is wedged
 * @param jumpRiseMargin        jump where the next waypoint rises above maxStepUp + this ...
 * @param jumpApproach          ... once within this horizontal distance of it
 */
public record GroundAgentDesc(
        GroundProfile profile,
        NavLimits limits,
        int snapDown,
        int snapUp,
        float repathInterval,
        float noPathRetry,
        float saturatedRetry,
        float goalDrift,
        float waypointRadius,
        float waypointVerticalSlack,
        float stuckSpeed,
        float stuckSeconds,
        float jumpRiseMargin,
        float jumpApproach) {

    void write(java.lang.foreign.MemorySegment s) {
        CendaNav.writeGroundProfile(s, cn_ground_agent_desc.profile, profile);
        CendaNav.writeLimits(s, cn_ground_agent_desc.limits, limits);
        cn_ground_agent_desc.set_snap_down(s, snapDown);
        cn_ground_agent_desc.set_snap_up(s, snapUp);
        cn_ground_agent_desc.set_repath_interval(s, repathInterval);
        cn_ground_agent_desc.set_no_path_retry(s, noPathRetry);
        cn_ground_agent_desc.set_saturated_retry(s, saturatedRetry);
        cn_ground_agent_desc.set_goal_drift(s, goalDrift);
        cn_ground_agent_desc.set_waypoint_radius(s, waypointRadius);
        cn_ground_agent_desc.set_waypoint_vertical_slack(s, waypointVerticalSlack);
        cn_ground_agent_desc.set_stuck_speed(s, stuckSpeed);
        cn_ground_agent_desc.set_stuck_seconds(s, stuckSeconds);
        cn_ground_agent_desc.set_jump_rise_margin(s, jumpRiseMargin);
        cn_ground_agent_desc.set_jump_approach(s, jumpApproach);
    }
}
