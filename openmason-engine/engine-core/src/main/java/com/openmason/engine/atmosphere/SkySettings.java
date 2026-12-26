package com.openmason.engine.atmosphere;

import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;

/**
 * How the sky's light follows the sun and the moon: the Java mirror of {@code matm_sky_settings}
 * ({@code mason/atmosphere.h}, where every field is documented). Data the host owns, its palette and its curves;
 * the engine has none of its own, so every field must be set. Marshalling only: {@link SkyModel} checks and
 * evaluates it.
 */
public final class SkySettings {

    /** {@code sizeof(matm_sky_settings)}. */
    public static final long BYTES = 1204;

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
        Writer w = new Writer(out);
        w.track(ambient);
        w.track(zenith);
        w.track(horizon);
        w.rgb(moonlitZenith);
        w.rgb(moonlitHorizon);
        w.put(moonRiseLow, moonRiseHigh);
        w.track(exposure);
        w.put(moonlitExposure);
        w.ramp(daylight);
        w.ramp(nightAdaptation);
        w.put(nightAmbient, moonAmbient, nightAmbientDeg);
        w.rgb(sunColorLow);
        w.rgb(sunColorGolden);
        w.rgb(sunColorHigh);
        w.put(sunGoldenY, sunWhiteY, sunFullY, keySwitchY);
        w.rgb(moonColor);
        w.put(moonKey, moonFullY);
        w.put(goldenSpanDeg, goldenCoverage, eveningCap);
        w.rgb(afterglow);
        w.window(afterglowWindow);
        w.put(shadowRise, shadowMaxDeg);
        w.window(twilightBand);
        w.window(painted);
        w.put(aerosolDusk, aerosolDawn, aerosolFullX);
        if (w.at != BYTES) throw new IllegalStateException("wrote " + w.at + " of " + BYTES + " bytes");
    }

    /** The struct's fields in order. */
    private static final class Writer {
        private final MemorySegment out;
        private long at;

        Writer(MemorySegment out) {
            this.out = out;
        }

        void put(float... values) {
            for (float v : values) {
                out.set(ValueLayout.JAVA_FLOAT, at, v);
                at += 4;
            }
        }

        void rgb(float[] color) {
            put(color[0], color[1], color[2]);
        }

        void ramp(Ramp r) {
            put(r.from(), r.to());
        }

        void window(Window w) {
            ramp(w.rise());
            ramp(w.fall());
        }

        void track(SkyTrack track) {
            track.writeTo(out.asSlice(at));
            at += SkyTrack.BYTES;
        }
    }
}
