package com.openmason.engine.atmosphere;

import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;

/**
 * A world's day and sky: the Java mirror of {@code matm_celestial_settings} ({@code mason/atmosphere.h}, where
 * every field is documented). Data the host owns: the engine holds no day length and no latitude of its own
 * ({@link MasonAtmosphere#celestialDefaults()} is a plain starting point). Marshalling only.
 */
public final class CelestialSettings {

    /** {@code sizeof(matm_celestial_settings)}. */
    public static final long BYTES = 48;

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
        out.set(ValueLayout.JAVA_LONG, 0, maxDay);
        out.set(ValueLayout.JAVA_INT, 8, ticksPerDay);
        out.set(ValueLayout.JAVA_FLOAT, 12, dayLengthSeconds);
        out.set(ValueLayout.JAVA_FLOAT, 16, latitudeDeg);
        out.set(ValueLayout.JAVA_FLOAT, 20, declinationDeg);
        out.set(ValueLayout.JAVA_FLOAT, 24, twilightDilation);
        out.set(ValueLayout.JAVA_FLOAT, 28, maxSpeed);
        out.set(ValueLayout.JAVA_DOUBLE, 32, moonCycleDays);
        out.set(ValueLayout.JAVA_DOUBLE, 40, moonEpochDays);
    }

    /** Reads the struct from {@code in}. */
    public static CelestialSettings readFrom(MemorySegment in) {
        CelestialSettings s = new CelestialSettings();
        s.maxDay = in.get(ValueLayout.JAVA_LONG, 0);
        s.ticksPerDay = in.get(ValueLayout.JAVA_INT, 8);
        s.dayLengthSeconds = in.get(ValueLayout.JAVA_FLOAT, 12);
        s.latitudeDeg = in.get(ValueLayout.JAVA_FLOAT, 16);
        s.declinationDeg = in.get(ValueLayout.JAVA_FLOAT, 20);
        s.twilightDilation = in.get(ValueLayout.JAVA_FLOAT, 24);
        s.maxSpeed = in.get(ValueLayout.JAVA_FLOAT, 28);
        s.moonCycleDays = in.get(ValueLayout.JAVA_DOUBLE, 32);
        s.moonEpochDays = in.get(ValueLayout.JAVA_DOUBLE, 40);
        return s;
    }
}
