package com.openmason.engine.nav;

/**
 * Bounds on one search ({@code cn_limits}).
 *
 * @param maxExpansions   hard cap on expanded nodes; the search returns its best partial chain then
 * @param maxCost         routes costing more are not explored; {@link Float#MAX_VALUE} for none
 * @param heuristicWeight multiplier on the heuristic, at least 1 (above 1 trades optimality for speed)
 * @param flags           {@code cn_limits.flags} (CN ABI 4): 0 = the plain search, or
 *                        {@link #VERTICAL_BOUND}
 */
public record NavLimits(int maxExpansions, float maxCost, float heuristicWeight, int flags) {

    /**
     * {@code CN_LIMITS_VERTICAL_BOUND}: ground searches add an admissible lower bound on the cost of the
     * height still to cover to their heuristic (the larger of it and the x/z octile distance), so a goal
     * mostly straight above or below the start (a cave under the walker, a camp down a shaft) does not
     * flood the level the walker starts on. Still optimal at weight 1, within the weight above it; may
     * pick another route among equal-cost ones. Air searches ignore it.
     */
    public static final int VERTICAL_BOUND = 1;

    private static final int KNOWN_FLAGS = VERTICAL_BOUND;

    public NavLimits {
        if (maxExpansions <= 0) {
            throw new IllegalArgumentException("maxExpansions must be positive: " + maxExpansions);
        }
        if (!(maxCost > 0.0f)) {
            throw new IllegalArgumentException("maxCost must be positive: " + maxCost);
        }
        if (!(heuristicWeight >= 1.0f)) {
            throw new IllegalArgumentException("heuristicWeight must be >= 1: " + heuristicWeight);
        }
        if ((flags & ~KNOWN_FLAGS) != 0) {
            throw new IllegalArgumentException("unknown NavLimits flags: 0x" + Integer.toHexString(flags));
        }
    }

    /** The plain search (no flags), as before CN ABI 4. */
    public NavLimits(int maxExpansions, float maxCost, float heuristicWeight) {
        this(maxExpansions, maxCost, heuristicWeight, 0);
    }

    /** These limits with {@link #VERTICAL_BOUND} set. */
    public NavLimits withVerticalBound() {
        return new NavLimits(maxExpansions, maxCost, heuristicWeight, flags | VERTICAL_BOUND);
    }

    public boolean verticalBound() {
        return (flags & VERTICAL_BOUND) != 0;
    }
}
