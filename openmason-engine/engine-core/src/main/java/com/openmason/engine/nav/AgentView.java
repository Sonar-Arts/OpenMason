package com.openmason.engine.nav;

/**
 * An agent's state after its last call ({@code cn_agent_view}). Written by the owner thread; the
 * fields are volatile so a reader on another thread (a debug overlay) sees a recent value. The goal is
 * in the agent's frame.
 */
public final class AgentView {

    public static final int IDLE = 0;
    public static final int SEARCHING = 1;
    public static final int FOLLOWING = 2;
    public static final int ARRIVED = 3;
    public static final int NO_PATH = 4;
    public static final int STUCK = 5;

    /** {@link #routeStatus()}: the agent holds no route ({@code CN_ROUTE_NONE}). */
    public static final int ROUTE_NONE = -1;
    /** {@link #routeStatus()}: the route reaches the goal ({@code CN_SEARCH_FOUND}). */
    public static final int ROUTE_FOUND = NavWorld.SEARCH_FOUND;
    /** {@link #routeStatus()}: the search ran out of expansions; the route ends at the best node so far. */
    public static final int ROUTE_PARTIAL_BUDGET = NavWorld.SEARCH_PARTIAL_BUDGET;
    /** {@link #routeStatus()}: the goal is unreachable; the route ends as close to it as the walker gets. */
    public static final int ROUTE_PARTIAL_UNREACHABLE = NavWorld.SEARCH_PARTIAL_UNREACHABLE;

    private volatile int status;
    private volatile int cursor;
    private volatile boolean hasGoal;
    private volatile int pathVersion;
    private volatile double goalX;
    private volatile double goalY;
    private volatile double goalZ;
    private volatile int pathPoints;
    private volatile int routeStatus = ROUTE_NONE;

    void set(int status, int cursor, boolean hasGoal, int pathVersion, double goalX, double goalY, double goalZ,
             int pathPoints, int routeStatus) {
        this.routeStatus = routeStatus;
        this.goalX = goalX;
        this.goalY = goalY;
        this.goalZ = goalZ;
        this.pathPoints = pathPoints;
        this.pathVersion = pathVersion;
        this.cursor = cursor;
        this.hasGoal = hasGoal;
        this.status = status;
    }

    /** One of the constants above. */
    public int status() {
        return status;
    }

    /** The waypoint being walked / flown toward. */
    public int cursor() {
        return cursor;
    }

    public boolean hasGoal() {
        return hasGoal;
    }

    /** Changes whenever the route changes. */
    public int pathVersion() {
        return pathVersion;
    }

    public double goalX() {
        return goalX;
    }

    public double goalY() {
        return goalY;
    }

    public double goalZ() {
        return goalZ;
    }

    public int pathPoints() {
        return pathPoints;
    }

    /**
     * How the route the agent holds was found ({@code cn_agent_view.route_status}): {@link #ROUTE_FOUND},
     * {@link #ROUTE_PARTIAL_BUDGET} or {@link #ROUTE_PARTIAL_UNREACHABLE} (a partial chain the agent still
     * walks as far as it goes, with status {@link #FOLLOWING}), or {@link #ROUTE_NONE} while it holds none.
     */
    public int routeStatus() {
        return routeStatus;
    }

    /** The route the agent holds is partial: it ends short of the goal. */
    public boolean routePartial() {
        int r = routeStatus;
        return r == ROUTE_PARTIAL_BUDGET || r == ROUTE_PARTIAL_UNREACHABLE;
    }
}
