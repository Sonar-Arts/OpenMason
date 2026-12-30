package com.openmason.engine.atmosphere;

import org.joml.Vector3f;

import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;

/**
 * The sky's light at one moment ({@code matm_sky_state}, {@code mason/atmosphere.h}): what the sky looks like and
 * what it, the sun and the moon cast on the world. One per frame: the sky shader, the fog, the clouds, the water and
 * the final pass all read it, so nothing glows brighter than the sky it hangs in. "y" is the height of a direction
 * (the sine of its elevation).
 *
 * <p>The vectors are shared and must not be modified; copy one to change it.
 *
 * @param ambient           the ambient light level: the day's curve, with the night's under it
 * @param dayAmbient        the ambient curve alone
 * @param moonLight         the moon's brightness × how far it has risen, 0..1
 * @param daylight          0 with the sun down, 1 in full day
 * @param evening           how much the evening's gold holds the sky overhead
 * @param exposure          multiplies the scene's linear light before the tone curve
 * @param nightAdaptation   0..1: how dark-adapted the eye is
 * @param painted           0..1: how much of the sky is the hand-painted one rather than the atmosphere
 * @param aerosol           the air's haze relative to a clear day's
 * @param zenith            the sky overhead, the evening's gold in it
 * @param horizon           ... and at the horizon
 * @param clearZenith       the same without the gold, which the sky shader and the fog draw per direction
 * @param clearHorizon      ... and at the horizon
 * @param skyColor          between zenith and horizon: what distance fades toward
 * @param clearSkyColor     ... and without the gold
 * @param sunsetColor       the gold at the horizon × how far it has grown in; black = none
 * @param sunsetCoverage    how far round from the sun it reaches ({@link SkyModel#sunsetWeight})
 * @param sunGlow           the afterglow: red light low toward the set sun, × its strength
 * @param earthShadowColor  the Earth's shadow, rising opposite the sun once it is down
 * @param earthShadowHeight its edge's height there (y)
 * @param twilightBand      0..1: how strongly it and the Belt of Venus over it show
 * @param sunDir            toward the sun
 * @param sunColor          sunlight's hue: white high up, gold low, the evening's orange on the horizon
 * @param sunLight          ... × what of it reaches the world: black once the sun is down
 * @param moonDir           toward the moon
 * @param moonPhase         0..1: 0 new, 0.5 full
 * @param keyDir            toward the light that casts shadows: the sun, or the moon at night
 * @param keyLight          its colour × strength
 * @param keyIsMoon         the moon is the key light
 * @param aureole           the painted glow the haze scatters round the sun, at its centre
 * @param aureoleWidth      its width, 1 − cos of the angle from the sun
 * @param seaHorizon        the sea's edge from the eye (y, 0 or below): 0 until {@link #veiled} sets it
 */
public record SkyState(float ambient, float dayAmbient, float moonLight, float daylight, float evening,
                       float exposure, float nightAdaptation, float painted, float aerosol,
                       Vector3f zenith, Vector3f horizon, Vector3f clearZenith, Vector3f clearHorizon,
                       Vector3f skyColor, Vector3f clearSkyColor,
                       Vector3f sunsetColor, float sunsetCoverage, Vector3f sunGlow,
                       Vector3f earthShadowColor, float earthShadowHeight, float twilightBand,
                       Vector3f sunDir, Vector3f sunColor, Vector3f sunLight, Vector3f moonDir, float moonPhase,
                       Vector3f keyDir, Vector3f keyLight, boolean keyIsMoon,
                       Vector3f aureole, float aureoleWidth, float seaHorizon) {

    /** {@code sizeof(matm_sky_state)}. */
    static final long BYTES = 256;

    private static final ValueLayout.OfFloat F32 = ValueLayout.JAVA_FLOAT;

    /**
     * This sky as seen through {@code veil} ({@code matm_sky_veiled}): its colours greyed, what the sun paints on it
     * dimmed, the aureole faded behind the sea's edge. The light on the world is not touched: how weather dims that
     * is the host's.
     *
     * @throws IllegalArgumentException when a value of the veil is outside its range
     */
    public SkyState veiled(SkyVeil veil) {
        return MasonAtmosphere.skyVeiled(this, veil);
    }

    static SkyState readFrom(MemorySegment in) {
        return new SkyState(f(in, 0), f(in, 1), f(in, 2), f(in, 3), f(in, 4), f(in, 5), f(in, 6), f(in, 7), f(in, 8),
            v(in, 9), v(in, 12), v(in, 15), v(in, 18), v(in, 21), v(in, 24),
            v(in, 27), f(in, 30), v(in, 31), v(in, 34), f(in, 37), f(in, 38),
            v(in, 39), v(in, 42), v(in, 45), v(in, 48), f(in, 51),
            v(in, 52), v(in, 55), in.get(ValueLayout.JAVA_INT, 58 * 4L) != 0,
            v(in, 59), f(in, 62), f(in, 63));
    }

    /** Writes the native struct ({@link #BYTES}). */
    public void writeTo(MemorySegment out) {
        float[] head = {ambient, dayAmbient, moonLight, daylight, evening, exposure, nightAdaptation, painted, aerosol};
        for (int i = 0; i < head.length; i++) put(out, i, head[i]);
        put(out, 9, zenith);
        put(out, 12, horizon);
        put(out, 15, clearZenith);
        put(out, 18, clearHorizon);
        put(out, 21, skyColor);
        put(out, 24, clearSkyColor);
        put(out, 27, sunsetColor);
        put(out, 30, sunsetCoverage);
        put(out, 31, sunGlow);
        put(out, 34, earthShadowColor);
        put(out, 37, earthShadowHeight);
        put(out, 38, twilightBand);
        put(out, 39, sunDir);
        put(out, 42, sunColor);
        put(out, 45, sunLight);
        put(out, 48, moonDir);
        put(out, 51, moonPhase);
        put(out, 52, keyDir);
        put(out, 55, keyLight);
        out.set(ValueLayout.JAVA_INT, 58 * 4L, keyIsMoon ? 1 : 0);
        put(out, 59, aureole);
        put(out, 62, aureoleWidth);
        put(out, 63, seaHorizon);
    }

    private static float f(MemorySegment in, int word) {
        return in.get(F32, word * 4L);
    }

    private static Vector3f v(MemorySegment in, int word) {
        return new Vector3f(f(in, word), f(in, word + 1), f(in, word + 2));
    }

    private static void put(MemorySegment out, int word, float value) {
        out.set(F32, word * 4L, value);
    }

    private static void put(MemorySegment out, int word, Vector3f value) {
        put(out, word, value.x);
        put(out, word + 1, value.y);
        put(out, word + 2, value.z);
    }
}
