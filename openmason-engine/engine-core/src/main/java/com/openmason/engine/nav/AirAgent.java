package com.openmason.engine.nav;

import com.openmason.engine.abi.NavAbi;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.ref.Cleaner;

import static com.openmason.engine.nav.CendaNav.F64;
import static com.openmason.engine.nav.CendaNav.I32;

/**
 * One flyer's navigation (native {@code cn_air_agent}, OpenMason #116): routes to a horizon along the
 * bearing to a far destination, re-planned as the flyer advances, and publishes the point to fly at
 * ({@link #steerTarget}). It does not steer. The state machine lives in C++; this class only marshals.
 *
 * <p><b>Frame.</b> As {@link GroundAgent}: positions (flyer, destination, cruise altitude, route,
 * steer target) are doubles in the agent's own frame ({@link #create}, {@link #setOrigin}).
 *
 * <p><b>Threads.</b> As {@link GroundAgent}: calls on the simulating thread, {@link #view()} and
 * {@link #path()} readable anywhere.
 */
public final class AirAgent implements AutoCloseable {

    private static final Cleaner CLEANER = Cleaner.create();

    private final MemorySegment agent;
    private final Cleaner.Cleanable cleanable;
    private final AgentView view = new AgentView();
    private volatile NavPath path = NavPath.EMPTY;
    private int fetchedVersion;
    private boolean closed;

    private final Arena arena = Arena.ofAuto();
    private final MemorySegment viewOut;
    private final MemorySegment target;
    private final MemorySegment completeOut;
    private MemorySegment points;

    private AirAgent(MemorySegment agent) {
        this.agent = agent;
        this.viewOut = arena.allocate(CendaNav.VIEW_BYTES, 8);
        this.target = arena.allocate(F64, 3);
        this.completeOut = arena.allocate(I32, 1);
        this.points = arena.allocate(F64, 3 * 16);
        this.cleanable = CLEANER.register(this, new Destroy(agent));
    }

    /**
     * An agent for a flyer at (x, y, z); its cruise altitude starts at y.
     *
     * @throws IllegalStateException when Cenda navigation is unavailable (the message says why)
     */
    public static AirAgent create(AirAgentDesc desc, double x, double y, double z) {
        return create(desc, 0L, 0L, 0L, x, y, z);
    }

    /** An agent whose frame origin is (originX, originY, originZ), for a flyer at the frame position (x, y, z). */
    public static AirAgent create(AirAgentDesc desc, long originX, long originY, long originZ, double x, double y,
                                  double z) {
        CendaNav.requireAvailable();
        try (Arena a = Arena.ofConfined()) {
            MemorySegment d = a.allocate(CendaNav.AIR_AGENT_DESC_BYTES, 8);
            desc.write(d);
            MemorySegment o = CendaNav.origin(a, originX, originY, originZ);
            MemorySegment ag = NavAbi.cn_air_agent_create(d, o, x, y, z);
            if (ag.equals(MemorySegment.NULL)) {
                throw new IllegalArgumentException("cn_air_agent_create: " + CendaNav.lastError());
            }
            return new AirAgent(ag);
        }
    }

    private record Destroy(MemorySegment agent) implements Runnable {
        @Override
        public void run() {
            try {
                NavAbi.cn_air_agent_destroy(agent);
            } catch (Throwable ignored) {
                // the process is releasing the agent
            }
        }
    }

    public AgentView view() {
        return view;
    }

    /** The route being flown; never null, possibly {@link NavPath#EMPTY}. */
    public NavPath path() {
        return path;
    }

    private MemorySegment a() {
        if (closed) {
            throw new IllegalStateException("AirAgent is closed");
        }
        return agent;
    }

    /** The altitude routes prefer: they hold it and leave it only where terrain forces them to. */
    public void setCruiseAltitude(double altitude) {
        NavAbi.cn_air_agent_set_cruise(a(), altitude);
    }

    /** Sets the far destination. Cheap to repeat every tick; re-planning is throttled. */
    public void moveTo(double x, double y, double z) {
        check(NavAbi.cn_air_agent_move_to(a(), x, y, z, viewOut), "cn_air_agent_move_to");
        published();
    }

    /** Abandons the destination and the route. {@code world} may be null. */
    public void stop(NavWorld world) {
        check(NavAbi.cn_air_agent_stop(a(), NavWorld.handleOrNull(world), viewOut), "cn_air_agent_stop");
        published();
    }

    /** Drops the route but keeps the destination, searching again at once. */
    public void replan(NavWorld world) {
        check(NavAbi.cn_air_agent_replan(a(), NavWorld.handleOrNull(world), viewOut),
            "cn_air_agent_replan");
        published();
    }

    /** One tick at the flyer's position. {@code world} may be null (no service: the agent backs off). */
    public void tick(NavWorld world, double x, double y, double z, float deltaTime) {
        check(NavAbi.cn_air_agent_tick(a(), NavWorld.handleOrNull(world), x, y, z, deltaTime, viewOut),
            "cn_air_agent_tick");
        published();
    }

    /**
     * The point to fly at from (x, y, z), written to {@code out[0..2]}: the next waypoint, or the
     * horizon along the bearing while there is no route.
     */
    public double[] steerTarget(double x, double y, double z, double[] out) {
        check(NavAbi.cn_air_agent_steer_target(a(), x, y, z, target), "cn_air_agent_steer_target");
        out[0] = target.get(F64, 0);
        out[1] = target.get(F64, 8);
        out[2] = target.get(F64, 16);
        return out;
    }

    /**
     * Moves the agent's frame origin: destination, cruise altitude, route and plan origin shift by
     * old - new.
     */
    public void setOrigin(long ox, long oy, long oz) {
        check(NavAbi.cn_air_agent_set_origin(a(), ox, oy, oz), "cn_air_agent_set_origin");
        path = fetchPath();
    }

    private static void check(int rc, String call) {
        if (rc != 0) {
            throw new IllegalStateException(call + ": " + CendaNav.lastError());
        }
    }

    private void published() {
        CendaNav.readView(viewOut, view);
        int version = view.pathVersion();
        if (version != fetchedVersion) {
            fetchedVersion = version;
            path = fetchPath();
        }
    }

    private NavPath fetchPath() {
        int n = NavAbi.cn_air_agent_path(agent, MemorySegment.NULL, 0, completeOut);
        if (n == 0) {
            return NavPath.EMPTY;
        }
        if (points.byteSize() < (long) n * 24L) {
            points = arena.allocate(F64, (long) n * 3L);
        }
        n = NavAbi.cn_air_agent_path(agent, points, n, completeOut);
        double[] xyz = new double[n * 3];
        MemorySegment.copy(points, F64, 0, xyz, 0, xyz.length);
        return new NavPath(xyz, completeOut.get(I32, 0) != 0);
    }

    @Override
    public void close() {
        if (!closed) {
            closed = true;
            cleanable.clean();
        }
    }
}
