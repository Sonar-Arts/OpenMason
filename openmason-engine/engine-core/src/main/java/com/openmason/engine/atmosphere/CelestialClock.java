package com.openmason.engine.atmosphere;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;
import java.lang.invoke.VarHandle;

/**
 * A world clock in ticks ({@code matm_clock}, {@code mason/atmosphere.h}): absolute time = day x ticks per day +
 * tick. Advancing carries the fraction of a tick between calls, so steps shorter than a tick still add up.
 *
 * <p>Threading: one thread writes a clock ({@link #advance}, {@link #set}, {@link #nudgeTo}); {@link #total} may be
 * read from any thread while it runs (the time is one atomic 64-bit value, so day and tick always come from the
 * same instant). Thin binding: the arithmetic and its range checks are native.
 */
public final class CelestialClock {

    private static final VarHandle TOTAL = ValueLayout.JAVA_LONG.varHandle();

    private final CelestialModel model;
    /** {@code matm_clock}: total_ticks @0, sub_tick @8, speed @12, frozen @16. */
    private final MemorySegment clock = Arena.ofAuto().allocate(24, 8);

    /**
     * @throws IllegalArgumentException when {@code totalTicks} is outside 0..{@link CelestialModel#maxTotalTicks()}
     */
    public CelestialClock(CelestialModel model, long totalTicks) {
        this.model = model;
        try {
            MasonAtmosphere.check((int) MasonAtmosphere.CLOCK_INIT.invokeExact(clock, model.struct(), totalTicks),
                "matm_clock_init");
        } catch (Throwable t) {
            throw MasonAtmosphere.rethrow(t);
        }
    }

    public CelestialModel model() {
        return model;
    }

    /** The absolute time now. Safe from any thread. */
    public long total() {
        return (long) TOTAL.getVolatile(clock, 0L);
    }

    /**
     * Advances by {@code deltaSeconds} of real time at the clock's speed; a frozen clock stays put.
     *
     * @throws IllegalArgumentException when {@code deltaSeconds} is negative or not finite, or the step would pass
     *                                  the last tick
     */
    public void advance(float deltaSeconds) {
        try {
            MasonAtmosphere.check((int) MasonAtmosphere.CLOCK_ADVANCE.invokeExact(clock, model.struct(), deltaSeconds),
                "matm_clock_advance");
        } catch (Throwable t) {
            throw MasonAtmosphere.rethrow(t);
        }
    }

    /** Sets the absolute time and drops the carried fraction. @throws IllegalArgumentException when out of range */
    public void set(long totalTicks) {
        try {
            MasonAtmosphere.check((int) MasonAtmosphere.CLOCK_SET.invokeExact(clock, model.struct(), totalTicks),
                "matm_clock_set");
        } catch (Throwable t) {
            throw MasonAtmosphere.rethrow(t);
        }
    }

    /** Sets the time of day ({@code tick} wrapped into a day), staying on the current day. */
    public void setTimeOfDay(long tick) {
        try {
            MasonAtmosphere.check((int) MasonAtmosphere.CLOCK_SET_TIME_OF_DAY.invokeExact(clock, model.struct(), tick),
                "matm_clock_set_time_of_day");
        } catch (Throwable t) {
            throw MasonAtmosphere.rethrow(t);
        }
    }

    public float speed() {
        return clock.get(ValueLayout.JAVA_FLOAT, 12);
    }

    /** @throws IllegalArgumentException unless finite and within 0..the settings' max speed */
    public void speed(float speed) {
        try {
            MasonAtmosphere.check((int) MasonAtmosphere.CLOCK_SET_SPEED.invokeExact(clock, model.struct(), speed),
                "matm_clock_set_speed");
        } catch (Throwable t) {
            throw MasonAtmosphere.rethrow(t);
        }
    }

    public boolean frozen() {
        return clock.get(ValueLayout.JAVA_INT, 16) != 0;
    }

    public void frozen(boolean frozen) {
        clock.set(ValueLayout.JAVA_INT, 16, frozen ? 1 : 0);
    }

    /**
     * Steers this (following) clock toward an authority's sample: an error in the time of day above
     * {@code snapTicks} snaps outright, a smaller one is corrected by {@code convergeFraction} of itself over the
     * shorter way round the day; the day follows the authority's.
     *
     * @throws IllegalArgumentException when {@code authorityTicks} is out of range
     */
    public void nudgeTo(long authorityTicks, long snapTicks, float convergeFraction) {
        try {
            MasonAtmosphere.check((int) MasonAtmosphere.CLOCK_NUDGE.invokeExact(clock, model.struct(), authorityTicks,
                snapTicks, convergeFraction), "matm_clock_nudge");
        } catch (Throwable t) {
            throw MasonAtmosphere.rethrow(t);
        }
    }
}
