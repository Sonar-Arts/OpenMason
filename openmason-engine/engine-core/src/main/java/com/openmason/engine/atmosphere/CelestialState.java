package com.openmason.engine.atmosphere;

import com.openmason.engine.abi.AtmosphereAbi.matm_celestial_state;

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
    public static final long BYTES = matm_celestial_state.BYTES;

    private static final ValueLayout.OfFloat F32 = ValueLayout.JAVA_FLOAT;

    static CelestialState readFrom(MemorySegment in) {
        return new CelestialState(matm_celestial_state.get_day(in), matm_celestial_state.get_tick(in),
            matm_celestial_state.get_day_progress(in), matm_celestial_state.get_sky_angle(in),
            matm_celestial_state.get_sun_direction(in, 0), matm_celestial_state.get_sun_direction(in, 1), matm_celestial_state.get_sun_direction(in, 2),
            matm_celestial_state.get_moon_direction(in, 0), matm_celestial_state.get_moon_direction(in, 1), matm_celestial_state.get_moon_direction(in, 2),
            matm_celestial_state.get_pole(in, 0), matm_celestial_state.get_pole(in, 1), matm_celestial_state.get_pole(in, 2),
            matm_celestial_state.get_sun_elevation_deg(in), matm_celestial_state.get_moon_phase(in), matm_celestial_state.get_moon_elongation(in), matm_celestial_state.get_moon_illuminated(in), matm_celestial_state.get_moon_brightness(in));
    }

    /** Writes the native struct ({@link #BYTES}). */
    public void writeTo(MemorySegment out) {
        matm_celestial_state.set_day(out, day);
        matm_celestial_state.set_tick(out, tick);
        matm_celestial_state.set_day_progress(out, dayProgress);
        matm_celestial_state.set_sky_angle(out, skyAngle);
        matm_celestial_state.set_sun_direction(out, 0, sunX);
        matm_celestial_state.set_sun_direction(out, 1, sunY);
        matm_celestial_state.set_sun_direction(out, 2, sunZ);
        matm_celestial_state.set_moon_direction(out, 0, moonX);
        matm_celestial_state.set_moon_direction(out, 1, moonY);
        matm_celestial_state.set_moon_direction(out, 2, moonZ);
        matm_celestial_state.set_pole(out, 0, poleX);
        matm_celestial_state.set_pole(out, 1, poleY);
        matm_celestial_state.set_pole(out, 2, poleZ);
        matm_celestial_state.set_sun_elevation_deg(out, sunElevationDeg);
        matm_celestial_state.set_moon_phase(out, moonPhase);
        matm_celestial_state.set_moon_elongation(out, moonElongation);
        matm_celestial_state.set_moon_illuminated(out, moonIlluminated);
        matm_celestial_state.set_moon_brightness(out, moonBrightness);
    }
}
