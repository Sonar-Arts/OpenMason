package com.openmason.engine.nav;

import com.openmason.engine.abi.NavAbi.cn_air_agent_desc;

/**
 * Everything that tunes an {@link AirAgent} ({@code cn_air_agent_desc}).
 *
 * @param profile        how the flyer routes (its cruiseY is ignored: each agent has its own)
 * @param limits         bounds on each search
 * @param planRange      how far ahead one search plans
 * @param replanTravel   distance flown before re-planning
 * @param replanInterval minimum seconds between searches
 * @param noPathRetry    back-off after a search found nothing
 * @param saturatedRetry back-off when the service refused
 * @param waypointRadius distance that passes a waypoint
 * @param goalRadius     a search's arrival radius, in blocks
 * @param goalSnapCells  a search's goal is nudged onto flyable air within this many cells
 */
public record AirAgentDesc(
        AirProfile profile,
        NavLimits limits,
        float planRange,
        float replanTravel,
        float replanInterval,
        float noPathRetry,
        float saturatedRetry,
        float waypointRadius,
        float goalRadius,
        int goalSnapCells) {

    void write(java.lang.foreign.MemorySegment s) {
        CendaNav.writeAirProfile(s, cn_air_agent_desc.profile, profile);
        CendaNav.writeLimits(s, cn_air_agent_desc.limits, limits);
        cn_air_agent_desc.set_plan_range(s, planRange);
        cn_air_agent_desc.set_replan_travel(s, replanTravel);
        cn_air_agent_desc.set_replan_interval(s, replanInterval);
        cn_air_agent_desc.set_no_path_retry(s, noPathRetry);
        cn_air_agent_desc.set_saturated_retry(s, saturatedRetry);
        cn_air_agent_desc.set_waypoint_radius(s, waypointRadius);
        cn_air_agent_desc.set_goal_radius(s, goalRadius);
        cn_air_agent_desc.set_goal_snap_cells(s, goalSnapCells);
        cn_air_agent_desc.set_reserved(s, 0, 0);
        cn_air_agent_desc.set_reserved(s, 1, 0);
    }
}
