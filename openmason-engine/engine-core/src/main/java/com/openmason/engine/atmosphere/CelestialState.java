package com.openmason.engine.atmosphere;

import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;

/**
 * The sky at one moment: the Java mirror of {@code matm_celestial_state} ({@code mason/atmosphere.h}).
 * Directions are unit vectors toward the body, as x, y, z.
 *
 * @param day              whole days elapsed
 * @param tick             the tick of the day
 * @param dayProgress      tick / ticks per day
 * @param skyAngle         the sky's hour angle, radians: 0 with the sun on the meridian
 * @param sunElevationDeg  the sun's height above the horizon, degrees
 * @param moonPhase        0..1: 0 new, 0.5 full
 * @param moonElongation   the angle from sun to moon, radians
 * @param moonIlluminated  the sunlit share of the disc
 * @param moonBrightness   its light relative to a full moon
 */
public record CelestialState(long day, long tick, float dayProgress, float skyAngle,
                             float sunX, float sunY, float sunZ,
                             float moonX, float moonY, float moonZ,
                             float poleX, float poleY, float poleZ,
                             float sunElevationDeg, float moonPhase, float moonElongation,
                             float moonIlluminated, float moonBrightness) {

    /** {@code sizeof(matm_celestial_state)}. */
    public static final long BYTES = 80;

    private static final ValueLayout.OfFloat F32 = ValueLayout.JAVA_FLOAT;

    static CelestialState readFrom(MemorySegment in) {
        return new CelestialState(in.get(ValueLayout.JAVA_LONG, 0), in.get(ValueLayout.JAVA_LONG, 8),
            in.get(F32, 16), in.get(F32, 20),
            in.get(F32, 24), in.get(F32, 28), in.get(F32, 32),
            in.get(F32, 36), in.get(F32, 40), in.get(F32, 44),
            in.get(F32, 48), in.get(F32, 52), in.get(F32, 56),
            in.get(F32, 60), in.get(F32, 64), in.get(F32, 68), in.get(F32, 72), in.get(F32, 76));
    }

    /** Writes the native struct ({@link #BYTES}). */
    public void writeTo(MemorySegment out) {
        out.set(ValueLayout.JAVA_LONG, 0, day);
        out.set(ValueLayout.JAVA_LONG, 8, tick);
        float[] f = {dayProgress, skyAngle, sunX, sunY, sunZ, moonX, moonY, moonZ, poleX, poleY, poleZ,
            sunElevationDeg, moonPhase, moonElongation, moonIlluminated, moonBrightness};
        for (int i = 0; i < f.length; i++) out.set(F32, 16 + i * 4L, f[i]);
    }
}
