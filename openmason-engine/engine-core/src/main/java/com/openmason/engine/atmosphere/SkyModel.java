package com.openmason.engine.atmosphere;

import org.joml.Vector3fc;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;

/**
 * The sky's light by the sun's and the moon's place ({@code matm_sky_at}, {@code mason/atmosphere.h}), for one
 * host's {@link SkySettings}: the palette, sunlight and moonlight, the evening's gold and the twilight after it, the
 * haze and the exposure, as one {@link SkyState}. Immutable (the settings are copied) and safe to share between
 * threads. The model is native; this holds its settings.
 */
public final class SkyModel {

    private final MemorySegment settings = Arena.ofAuto().allocate(SkySettings.BYTES, 4);

    public SkyModel(SkySettings settings) {
        settings.writeTo(this.settings);
    }

    /**
     * The sky at {@code celestial}'s moment.
     *
     * @throws IllegalArgumentException when a setting is outside its range
     * @throws IllegalStateException    when the native library is unavailable
     */
    public SkyState at(CelestialState celestial) {
        return MasonAtmosphere.skyAt(settings, celestial);
    }

    /**
     * How golden the evening sky is in direction {@code dir} (unit), 0..1 ({@code matm_sunset_weight}): the shape
     * {@code /shaders/sky/painted_horizon.glsl} gives the sky and the fog.
     */
    public static float sunsetWeight(float coverage, Vector3fc dir, Vector3fc sunDirection) {
        return MasonAtmosphere.sunsetWeight(coverage, dir, sunDirection);
    }

    /**
     * The sea's edge from {@code eyeAboveSea} blocks over it, the sea being drawn out to {@code reach} blocks: the
     * sine of its elevation, 0 or below ({@code matm_sea_horizon}).
     */
    public static float seaHorizon(float eyeAboveSea, float reach) {
        return MasonAtmosphere.seaHorizon(eyeAboveSea, reach);
    }
}
