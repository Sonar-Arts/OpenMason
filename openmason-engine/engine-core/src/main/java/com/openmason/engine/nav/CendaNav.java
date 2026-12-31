package com.openmason.engine.nav;

import com.openmason.engine.abi.NavAbi;
import com.openmason.engine.abi.NavAbi.cn_agent_view;
import com.openmason.engine.abi.NavAbi.cn_air_agent_desc;
import com.openmason.engine.abi.NavAbi.cn_air_profile;
import com.openmason.engine.abi.NavAbi.cn_air_query;
import com.openmason.engine.abi.NavAbi.cn_apply;
import com.openmason.engine.abi.NavAbi.cn_body;
import com.openmason.engine.abi.NavAbi.cn_flood_cell;
import com.openmason.engine.abi.NavAbi.cn_flood_query;
import com.openmason.engine.abi.NavAbi.cn_ground_agent_desc;
import com.openmason.engine.abi.NavAbi.cn_ground_profile;
import com.openmason.engine.abi.NavAbi.cn_ground_query;
import com.openmason.engine.abi.NavAbi.cn_limits;
import com.openmason.engine.abi.NavAbi.cn_reach_cell;
import com.openmason.engine.abi.NavAbi.cn_reach_query;
import com.openmason.engine.abi.NavAbi.cn_search_info;
import com.openmason.engine.abi.NavAbi.cn_stats;
import com.openmason.engine.abi.NavAbi.cn_steering_desc;
import com.openmason.engine.abi.NavAbi.cn_world_desc;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;

/**
 * FFM symbols of Cenda navigation ({@code cn_*} in {@code libcenda_kernels}, contract in
 * {@code cenda/native/kernels/include/cenda/nav.h}, OpenMason #116), plus the struct layouts. Only the
 * library handshake, the handles and the marshalling helpers live here; {@link NavWorld},
 * {@link GroundAgent}, {@link AirAgent}, {@link NavProbes} and {@link Steer} are the API.
 *
 * <p>No Java fallback: when the library is missing or fails the {@code cn_abi_version} handshake,
 * {@link #isAvailable()} is false and every factory throws with {@link #unavailableReason()}.
 *
 * <p>ABI 3 (OpenMason #142): cells are absolute {@code long}s, positions {@code double}s relative to a
 * frame origin (the nav world's, an agent's, or for probes the physics world's), Y signed and
 * unbounded.
 */
public final class CendaNav {

    static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT;
    static final ValueLayout.OfLong I64 = ValueLayout.JAVA_LONG;
    static final ValueLayout.OfFloat F32 = ValueLayout.JAVA_FLOAT;
    static final ValueLayout.OfDouble F64 = ValueLayout.JAVA_DOUBLE;
    static final java.lang.foreign.AddressLayout ADDR = ValueLayout.ADDRESS;

    // struct sizes (nav.h, ABI 3; unchanged in 4)
    static final long LIMITS_BYTES = cn_limits.BYTES;
    static final long GROUND_PROFILE_BYTES = cn_ground_profile.BYTES;
    static final long AIR_PROFILE_BYTES = cn_air_profile.BYTES;
    static final long WORLD_DESC_BYTES = cn_world_desc.BYTES;
    static final long STATS_BYTES = cn_stats.BYTES;
    static final long GROUND_QUERY_BYTES = cn_ground_query.BYTES;
    static final long AIR_QUERY_BYTES = cn_air_query.BYTES;
    static final long SEARCH_INFO_BYTES = cn_search_info.BYTES;
    static final long BODY_BYTES = cn_body.BYTES;
    static final long APPLY_BYTES = cn_apply.BYTES;
    static final long VIEW_BYTES = cn_agent_view.BYTES;
    static final long GROUND_AGENT_DESC_BYTES = cn_ground_agent_desc.BYTES;
    static final long STEERING_DESC_BYTES = cn_steering_desc.BYTES; // ABI 5: no model yaw offset
    static final long REACH_QUERY_BYTES = cn_reach_query.BYTES;
    static final long REACH_CELL_BYTES = cn_reach_cell.BYTES;
    static final long AIR_AGENT_DESC_BYTES = cn_air_agent_desc.BYTES;
    static final long FLOOD_QUERY_BYTES = cn_flood_query.BYTES;
    static final long FLOOD_CELL_BYTES = cn_flood_cell.BYTES;

    private static final String FAILURE = NavAbi.API.failure();

    private CendaNav() {
    }

    /** True when native navigation loaded and passed its handshake. */
    public static boolean isAvailable() {
        return FAILURE == null;
    }

    /** Why native navigation is unavailable, or null when it is available. */
    public static String unavailableReason() {
        return FAILURE;
    }

    static void requireAvailable() {
        if (FAILURE != null) {
            throw new IllegalStateException("Cenda navigation unavailable: " + FAILURE);
        }
    }

    static String lastError() {
        try {
            MemorySegment text = NavAbi.cn_last_error();
            return text.reinterpret(1024).getString(0);
        } catch (Throwable t) {
            return "unknown error";
        }
    }

    static RuntimeException rethrow(Throwable t) {
        if (t instanceof RuntimeException r) return r;
        if (t instanceof Error e) throw e;
        return new IllegalStateException(t);
    }

    // ---- marshalling ----------------------------------------------------------------------------

    static void writeLimits(MemorySegment s, long o, NavLimits l) {
        cn_limits.set_max_expansions(s, o, l.maxExpansions());
        cn_limits.set_max_cost(s, o, l.maxCost());
        cn_limits.set_heuristic_weight(s, o, l.heuristicWeight());
        cn_limits.set_flags(s, o, l.flags());
    }

    static void writeGroundProfile(MemorySegment s, long o, GroundProfile p) {
        cn_ground_profile.set_height(s, o, p.height());
        cn_ground_profile.set_column_radius(s, o, p.columnRadius());
        cn_ground_profile.set_max_step_up(s, o, p.maxStepUp());
        cn_ground_profile.set_max_climb(s, o, p.maxClimb());
        cn_ground_profile.set_water_escape_climb(s, o, p.waterEscapeClimb());
        cn_ground_profile.set_max_fall(s, o, p.maxFall());
        cn_ground_profile.set_can_swim(s, o, p.canSwim() ? 1 : 0);
        cn_ground_profile.set_wade_cost(s, o, p.wadeCostMultiplier());
        cn_ground_profile.set_swim_cost(s, o, p.swimCostMultiplier());
        cn_ground_profile.set_step_cost(s, o, p.stepCost());
        cn_ground_profile.set_jump_cost(s, o, p.jumpCost());
        cn_ground_profile.set_fall_cost_per_block(s, o, p.fallCostPerBlock());
    }

    // cn_air_profile (48 bytes): int32 cell_size; float altitude, climb, descend; int32 allow_unknown;
    // float unknown_cost; double cruise_y; int64 min_y, max_y.
    static void writeAirProfile(MemorySegment s, long o, AirProfile p) {
        cn_air_profile.set_cell_size(s, o, p.cellSize());
        cn_air_profile.set_altitude_cost(s, o, p.altitudeCost());
        cn_air_profile.set_climb_cost(s, o, p.climbCost());
        cn_air_profile.set_descend_cost(s, o, p.descendCost());
        cn_air_profile.set_allow_unknown(s, o, p.allowUnknown() ? 1 : 0);
        cn_air_profile.set_unknown_cost(s, o, p.unknownCost());
        cn_air_profile.set_cruise_y(s, o, p.cruiseY());
        cn_air_profile.set_min_y(s, o, p.minY());
        cn_air_profile.set_max_y(s, o, p.maxY());
    }

    /** Writes a {@code cn_body} (64 bytes: double x, y, z; 8 floats; uint32 flags, reserved). */
    static void writeBody(MemorySegment s, AgentBody b) {
        cn_body.set_x(s, b.x);
        cn_body.set_y(s, b.y);
        cn_body.set_z(s, b.z);
        cn_body.set_yaw(s, b.yaw);
        cn_body.set_leg_height(s, b.legHeight);
        cn_body.set_half_width(s, b.halfWidth);
        cn_body.set_half_length(s, b.halfLength);
        cn_body.set_move_speed(s, b.moveSpeed);
        cn_body.set_speed_multiplier(s, b.speedMultiplier);
        cn_body.set_water_speed_factor(s, b.waterSpeedFactor);
        cn_body.set_swim_stroke_reach(s, b.swimStrokeReach);
        cn_body.set_flags(s, (b.onGround ? 1 : 0) | (b.inWater ? 2 : 0) | (b.gliding ? 4 : 0));
        cn_body.set_reserved(s, 0);
    }

    /** Reads a {@code cn_agent_view} (48 bytes) into an {@link AgentView}. */
    static void readView(MemorySegment v, AgentView out) {
        out.set(cn_agent_view.get_status(v), cn_agent_view.get_cursor(v), cn_agent_view.get_has_goal(v) != 0, cn_agent_view.get_path_version(v),
            cn_agent_view.get_goal_x(v), cn_agent_view.get_goal_y(v), cn_agent_view.get_goal_z(v), cn_agent_view.get_path_points(v), cn_agent_view.get_route_status(v));
    }

    /** Writes an absolute origin as three int64s ({@code const int64_t*} arguments). */
    static MemorySegment origin(java.lang.foreign.Arena arena, long ox, long oy, long oz) {
        MemorySegment o = arena.allocate(I64, 3);
        o.set(I64, 0, ox);
        o.set(I64, 8, oy);
        o.set(I64, 16, oz);
        return o;
    }
}
