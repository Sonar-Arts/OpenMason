package com.openmason.engine.atmosphere;

import com.openmason.engine.abi.AtmosphereAbi.matm_ramp;
import com.openmason.engine.abi.AtmosphereAbi.matm_sky_settings;
import com.openmason.engine.abi.AtmosphereAbi.matm_window;

import java.lang.foreign.MemorySegment;

/**
 * How the sky's light follows the sun and the moon: the Java mirror of {@code matm_sky_settings}
 * ({@code mason/atmosphere.h}, where every field is documented). Data the host owns, its palette and its curves;
 * the engine has none of its own, so every field must be set. Marshalling only: {@link SkyModel} checks and
 * evaluates it.
 */
public final class SkySettings {

    /** {@code sizeof(matm_sky_settings)}. */
    public static final long BYTES = matm_sky_settings.BYTES;

    /** A soft step ({@code matm_ramp}): 0 at {@code from}, 1 at {@code to}; either may be the larger. */
    public record Ramp(float from, float to) {
    }

    /** A span with soft ends ({@code matm_window}): rise × (1 − fall). */
    public record Window(Ramp rise, Ramp fall) {

        public static Window of(float riseFrom, float riseTo, float fallFrom, float fallTo) {
            return new Window(new Ramp(riseFrom, riseTo), new Ramp(fallFrom, fallTo));
        }
    }

    // Tracks by the sun's elevation, degrees. The first key of zenith, horizon and exposure is the moonless night.
    public SkyTrack ambient;
    public SkyTrack zenith;
    public SkyTrack horizon;
    public float[] moonlitZenith;
    public float[] moonlitHorizon;
    public float moonRiseLow;
    public float moonRiseHigh;

    /** In stops: the multiplier is 2^value ({@link #stops}). */
    public SkyTrack exposure;
    public float moonlitExposure;
    public Ramp daylight;
    public Ramp nightAdaptation;

    public float nightAmbient;
    public float moonAmbient;
    public float nightAmbientDeg;

    public float[] sunColorLow;
    public float[] sunColorGolden;
    public float[] sunColorHigh;
    public float sunGoldenY;
    public float sunWhiteY;
    public float sunFullY;
    public float keySwitchY;

    public float[] moonColor;
    public float moonKey;
    public float moonFullY;

    public float goldenSpanDeg;
    public float goldenCoverage;
    public float eveningCap;

    public float[] afterglow;
    public Window afterglowWindow;

    public float shadowRise;
    public float shadowMaxDeg;
    public Window twilightBand;

    public Window painted;

    public float aerosolDusk;
    public float aerosolDawn;
    public float aerosolFullX;

    /** An exposure multiplier in stops, what {@link #exposure} and {@link #moonlitExposure} hold. */
    public static float stops(float multiplier) {
        return (float) (Math.log(multiplier) / Math.log(2.0));
    }

    /** Writes the struct into {@code out} (at least {@link #BYTES}). */
    void writeTo(MemorySegment out) {
        ambient.writeTo(matm_sky_settings.slice_ambient(out, 0));
        zenith.writeTo(matm_sky_settings.slice_zenith(out, 0));
        horizon.writeTo(matm_sky_settings.slice_horizon(out, 0));
        for (int i = 0; i < 3; i++) matm_sky_settings.set_moonlit_zenith(out, i, moonlitZenith[i]);
        for (int i = 0; i < 3; i++) matm_sky_settings.set_moonlit_horizon(out, i, moonlitHorizon[i]);
        matm_sky_settings.set_moon_rise_low(out, moonRiseLow);
        matm_sky_settings.set_moon_rise_high(out, moonRiseHigh);
        exposure.writeTo(matm_sky_settings.slice_exposure(out, 0));
        matm_sky_settings.set_moonlit_exposure(out, moonlitExposure);
        ramp(out, matm_sky_settings.daylight, daylight);
        ramp(out, matm_sky_settings.night_adaptation, nightAdaptation);
        matm_sky_settings.set_night_ambient(out, nightAmbient);
        matm_sky_settings.set_moon_ambient(out, moonAmbient);
        matm_sky_settings.set_night_ambient_deg(out, nightAmbientDeg);
        for (int i = 0; i < 3; i++) matm_sky_settings.set_sun_color_low(out, i, sunColorLow[i]);
        for (int i = 0; i < 3; i++) matm_sky_settings.set_sun_color_golden(out, i, sunColorGolden[i]);
        for (int i = 0; i < 3; i++) matm_sky_settings.set_sun_color_high(out, i, sunColorHigh[i]);
        matm_sky_settings.set_sun_golden_y(out, sunGoldenY);
        matm_sky_settings.set_sun_white_y(out, sunWhiteY);
        matm_sky_settings.set_sun_full_y(out, sunFullY);
        matm_sky_settings.set_key_switch_y(out, keySwitchY);
        for (int i = 0; i < 3; i++) matm_sky_settings.set_moon_color(out, i, moonColor[i]);
        matm_sky_settings.set_moon_key(out, moonKey);
        matm_sky_settings.set_moon_full_y(out, moonFullY);
        matm_sky_settings.set_golden_span_deg(out, goldenSpanDeg);
        matm_sky_settings.set_golden_coverage(out, goldenCoverage);
        matm_sky_settings.set_evening_cap(out, eveningCap);
        for (int i = 0; i < 3; i++) matm_sky_settings.set_afterglow(out, i, afterglow[i]);
        window(out, matm_sky_settings.afterglow_window, afterglowWindow);
        matm_sky_settings.set_shadow_rise(out, shadowRise);
        matm_sky_settings.set_shadow_max_deg(out, shadowMaxDeg);
        window(out, matm_sky_settings.twilight_band, twilightBand);
        window(out, matm_sky_settings.painted, painted);
        matm_sky_settings.set_aerosol_dusk(out, aerosolDusk);
        matm_sky_settings.set_aerosol_dawn(out, aerosolDawn);
        matm_sky_settings.set_aerosol_full_x(out, aerosolFullX);
    }

    private static void ramp(MemorySegment out, long at, Ramp r) {
        matm_ramp.set_from(out, at, r.from());
        matm_ramp.set_to(out, at, r.to());
    }

    private static void window(MemorySegment out, long at, Window w) {
        ramp(out, at + matm_window.rise, w.rise());
        ramp(out, at + matm_window.fall, w.fall());
    }
}
