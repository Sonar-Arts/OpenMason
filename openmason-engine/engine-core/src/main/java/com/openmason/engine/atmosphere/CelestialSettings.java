package com.openmason.engine.atmosphere;

import com.openmason.engine.abi.AtmosphereAbi.matm_celestial_settings;

import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;

/**
 * A world's day and sky: the Java mirror of {@code matm_celestial_settings} ({@code mason/atmosphere.h}, where
 * every field is documented). Data the host owns: the engine holds no day length and no latitude of its own
 * ({@link MasonAtmosphere#celestialDefaults()} is a plain starting point). Marshalling only.
 */
public final class CelestialSettings {

    /** {@code sizeof(matm_celestial_settings)}. */
    public static final long BYTES = matm_celestial_settings.BYTES;

    public long maxDay;
    public int ticksPerDay;
    public float dayLengthSeconds;
    public float latitudeDeg;
    public float declinationDeg;
    public float twilightDilation;
    public float maxSpeed;
    public double moonCycleDays;
    public double moonEpochDays;

    /** Writes the struct into {@code out} (at least {@link #BYTES}, 8-aligned). */
    public void writeTo(MemorySegment out) {
        matm_celestial_settings.set_max_day(out, maxDay);
        matm_celestial_settings.set_ticks_per_day(out, ticksPerDay);
        matm_celestial_settings.set_day_length_seconds(out, dayLengthSeconds);
        matm_celestial_settings.set_latitude_deg(out, latitudeDeg);
        matm_celestial_settings.set_declination_deg(out, declinationDeg);
        matm_celestial_settings.set_twilight_dilation(out, twilightDilation);
        matm_celestial_settings.set_max_speed(out, maxSpeed);
        matm_celestial_settings.set_moon_cycle_days(out, moonCycleDays);
        matm_celestial_settings.set_moon_epoch_days(out, moonEpochDays);
    }

    /** Reads the struct from {@code in}. */
    public static CelestialSettings readFrom(MemorySegment in) {
        CelestialSettings s = new CelestialSettings();
        s.maxDay = matm_celestial_settings.get_max_day(in);
        s.ticksPerDay = matm_celestial_settings.get_ticks_per_day(in);
        s.dayLengthSeconds = matm_celestial_settings.get_day_length_seconds(in);
        s.latitudeDeg = matm_celestial_settings.get_latitude_deg(in);
        s.declinationDeg = matm_celestial_settings.get_declination_deg(in);
        s.twilightDilation = matm_celestial_settings.get_twilight_dilation(in);
        s.maxSpeed = matm_celestial_settings.get_max_speed(in);
        s.moonCycleDays = matm_celestial_settings.get_moon_cycle_days(in);
        s.moonEpochDays = matm_celestial_settings.get_moon_epoch_days(in);
        return s;
    }
}
