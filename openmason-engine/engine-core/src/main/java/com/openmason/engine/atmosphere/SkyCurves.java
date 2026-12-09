package com.openmason.engine.atmosphere;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;

/**
 * How the sky's light follows the sun and the moon: the Java mirror of {@code matm_sky_settings}
 * ({@code mason/atmosphere.h}). Three curves keyed by the sun's elevation (degrees) whose first key is the
 * moonless night; under moonlight that key moves toward the moonlit colour. The values are the host's.
 * Immutable and safe to share between threads.
 */
public final class SkyCurves {

    /** {@code sizeof(matm_sky_settings)}. */
    public static final long BYTES = 764;

    /**
     * The sky's light at one moment ({@code matm_sky_state}).
     *
     * @param ambient   the ambient curve at the sun's elevation
     * @param moonLight the moon's brightness x how far it has risen, 0..1
     * @param zenith    the sky's colour overhead (r, g, b)
     * @param horizon   ... and at the horizon
     */
    public record Light(float ambient, float moonLight, float[] zenith, float[] horizon) {
    }

    private final MemorySegment struct = Arena.ofAuto().allocate(BYTES, 4);

    /**
     * @param moonlitZenith  the night key of {@code zenith} under a full moon high in the sky (r, g, b)
     * @param moonlitHorizon ... and of {@code horizon}
     * @param moonRiseLow    moonlight fades in as the moon's height (the y of its direction) climbs from here ...
     * @param moonRiseHigh   ... to here
     */
    public SkyCurves(SkyTrack ambient, SkyTrack zenith, SkyTrack horizon, float[] moonlitZenith,
                     float[] moonlitHorizon, float moonRiseLow, float moonRiseHigh) {
        if (!(moonRiseLow < moonRiseHigh)) throw new IllegalArgumentException("moonRiseLow must be below moonRiseHigh");
        ambient.writeTo(struct);
        zenith.writeTo(struct.asSlice(SkyTrack.BYTES));
        horizon.writeTo(struct.asSlice(2 * SkyTrack.BYTES));
        for (int i = 0; i < 3; i++) {
            struct.set(ValueLayout.JAVA_FLOAT, 732 + i * 4L, moonlitZenith[i]);
            struct.set(ValueLayout.JAVA_FLOAT, 744 + i * 4L, moonlitHorizon[i]);
        }
        struct.set(ValueLayout.JAVA_FLOAT, 756, moonRiseLow);
        struct.set(ValueLayout.JAVA_FLOAT, 760, moonRiseHigh);
    }

    /**
     * The sky's light for {@code celestial} ({@code matm_sky_at}).
     *
     * @throws IllegalStateException when the native library is unavailable
     */
    public Light at(CelestialState celestial) {
        return MasonAtmosphere.skyAt(struct, celestial);
    }
}
