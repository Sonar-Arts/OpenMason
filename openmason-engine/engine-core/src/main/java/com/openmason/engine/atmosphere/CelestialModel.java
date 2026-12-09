package com.openmason.engine.atmosphere;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;

/**
 * A world's celestial cycle: where the sun and the moon stand at any moment of its clock, for the
 * {@link CelestialSettings} it was built from ({@code matm_celestial_*}, {@code mason/atmosphere.h}). Immutable
 * and safe to share between threads; needs no GL context, so a server uses the same model as its clients.
 * Thin binding: the arithmetic is native.
 */
public final class CelestialModel {

    private static final ValueLayout.OfFloat F32 = ValueLayout.JAVA_FLOAT;

    private final MemorySegment settings = Arena.ofAuto().allocate(CelestialSettings.BYTES, 8);
    private final CelestialSettings copy;
    private final long maxTotalTicks;

    /**
     * @throws IllegalArgumentException naming the first field outside its range
     * @throws IllegalStateException    when the native library is unavailable
     */
    public CelestialModel(CelestialSettings settings) {
        settings.writeTo(this.settings);
        MasonAtmosphere.checkCelestial(this.settings);
        this.copy = CelestialSettings.readFrom(this.settings);
        try {
            this.maxTotalTicks = (long) MasonAtmosphere.CLOCK_MAX_TOTAL.invokeExact(this.settings);
        } catch (Throwable t) {
            throw MasonAtmosphere.rethrow(t);
        }
    }

    /** The native settings struct, for the package's other bindings. */
    MemorySegment struct() {
        return settings;
    }

    public int ticksPerDay() {
        return copy.ticksPerDay;
    }

    /** The last valid absolute time: the final tick of the last day. */
    public long maxTotalTicks() {
        return maxTotalTicks;
    }

    /** A copy of the settings the model was built from. */
    public CelestialSettings settings() {
        return CelestialSettings.readFrom(settings);
    }

    /**
     * The sky at absolute time {@code totalTicks} (day x ticks per day + tick).
     *
     * @throws IllegalArgumentException when {@code totalTicks} is negative
     */
    public CelestialState at(long totalTicks) {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment out = arena.allocate(CelestialState.BYTES, 8);
            MasonAtmosphere.check((int) MasonAtmosphere.CEL_AT.invokeExact(settings, totalTicks, out), "matm_celestial_at");
            return CelestialState.readFrom(out);
        } catch (Throwable t) {
            throw MasonAtmosphere.rethrow(t);
        }
    }

    /** The sky's hour angle at {@code dayProgress} through a day, radians: 0 with the sun on the meridian. */
    public float skyAngle(float dayProgress) {
        try {
            return (float) MasonAtmosphere.CEL_SKY_ANGLE.invokeExact(settings, dayProgress);
        } catch (Throwable t) {
            throw MasonAtmosphere.rethrow(t);
        }
    }

    /**
     * The direction to a body on the sun's path at {@code dayProgress} through its own day (0 rising, 0.25
     * highest, 0.5 setting): x, y, z.
     */
    public float[] direction(float dayProgress) {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment out = arena.allocate(F32, 3);
            MasonAtmosphere.check((int) MasonAtmosphere.CEL_DIRECTION.invokeExact(settings, dayProgress, out),
                "matm_celestial_direction");
            return out.toArray(F32);
        } catch (Throwable t) {
            throw MasonAtmosphere.rethrow(t);
        }
    }

    /** The point the sky turns about: x, y, z. */
    public float[] pole() {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment out = arena.allocate(F32, 3);
            MasonAtmosphere.check((int) MasonAtmosphere.CEL_POLE.invokeExact(settings, out), "matm_celestial_pole");
            return out.toArray(F32);
        } catch (Throwable t) {
            throw MasonAtmosphere.rethrow(t);
        }
    }

    /** The moon's phase on {@code day} at {@code tick} of it, 0..1: 0 new, 0.5 full. */
    public float moonPhase(long day, long tick) {
        try {
            return (float) MasonAtmosphere.MOON_PHASE.invokeExact(settings, day, tick);
        } catch (Throwable t) {
            throw MasonAtmosphere.rethrow(t);
        }
    }
}
