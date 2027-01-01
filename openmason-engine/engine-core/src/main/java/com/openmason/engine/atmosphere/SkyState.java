package com.openmason.engine.atmosphere;

import com.openmason.engine.abi.AtmosphereAbi.matm_sky_state;

import org.joml.Vector3f;

import java.lang.foreign.MemorySegment;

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
    static final long BYTES = matm_sky_state.BYTES;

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
        return new SkyState(
            matm_sky_state.get_ambient(in), matm_sky_state.get_day_ambient(in), matm_sky_state.get_moon_light(in),
            matm_sky_state.get_daylight(in), matm_sky_state.get_evening(in), matm_sky_state.get_exposure(in),
            matm_sky_state.get_night_adaptation(in), matm_sky_state.get_painted(in), matm_sky_state.get_aerosol(in),
            new Vector3f(matm_sky_state.get_zenith(in, 0), matm_sky_state.get_zenith(in, 1),
                matm_sky_state.get_zenith(in, 2)),
            new Vector3f(matm_sky_state.get_horizon(in, 0), matm_sky_state.get_horizon(in, 1),
                matm_sky_state.get_horizon(in, 2)),
            new Vector3f(matm_sky_state.get_clear_zenith(in, 0), matm_sky_state.get_clear_zenith(in, 1),
                matm_sky_state.get_clear_zenith(in, 2)),
            new Vector3f(matm_sky_state.get_clear_horizon(in, 0), matm_sky_state.get_clear_horizon(in, 1),
                matm_sky_state.get_clear_horizon(in, 2)),
            new Vector3f(matm_sky_state.get_sky_color(in, 0), matm_sky_state.get_sky_color(in, 1),
                matm_sky_state.get_sky_color(in, 2)),
            new Vector3f(matm_sky_state.get_clear_sky_color(in, 0), matm_sky_state.get_clear_sky_color(in, 1),
                matm_sky_state.get_clear_sky_color(in, 2)),
            new Vector3f(matm_sky_state.get_sunset_color(in, 0), matm_sky_state.get_sunset_color(in, 1),
                matm_sky_state.get_sunset_color(in, 2)),
            matm_sky_state.get_sunset_coverage(in),
            new Vector3f(matm_sky_state.get_sun_glow(in, 0), matm_sky_state.get_sun_glow(in, 1),
                matm_sky_state.get_sun_glow(in, 2)),
            new Vector3f(matm_sky_state.get_earth_shadow(in, 0), matm_sky_state.get_earth_shadow(in, 1),
                matm_sky_state.get_earth_shadow(in, 2)),
            matm_sky_state.get_earth_shadow_height(in), matm_sky_state.get_twilight_band(in),
            new Vector3f(matm_sky_state.get_sun_direction(in, 0), matm_sky_state.get_sun_direction(in, 1),
                matm_sky_state.get_sun_direction(in, 2)),
            new Vector3f(matm_sky_state.get_sun_color(in, 0), matm_sky_state.get_sun_color(in, 1),
                matm_sky_state.get_sun_color(in, 2)),
            new Vector3f(matm_sky_state.get_sun_light(in, 0), matm_sky_state.get_sun_light(in, 1),
                matm_sky_state.get_sun_light(in, 2)),
            new Vector3f(matm_sky_state.get_moon_direction(in, 0), matm_sky_state.get_moon_direction(in, 1),
                matm_sky_state.get_moon_direction(in, 2)),
            matm_sky_state.get_moon_phase(in),
            new Vector3f(matm_sky_state.get_key_direction(in, 0), matm_sky_state.get_key_direction(in, 1),
                matm_sky_state.get_key_direction(in, 2)),
            new Vector3f(matm_sky_state.get_key_light(in, 0), matm_sky_state.get_key_light(in, 1),
                matm_sky_state.get_key_light(in, 2)),
            matm_sky_state.get_key_is_moon(in) != 0,
            new Vector3f(matm_sky_state.get_aureole(in, 0), matm_sky_state.get_aureole(in, 1),
                matm_sky_state.get_aureole(in, 2)),
            matm_sky_state.get_aureole_width(in), matm_sky_state.get_sea_horizon(in));
    }

    /** Writes the native struct ({@link #BYTES}). */
    public void writeTo(MemorySegment out) {
        matm_sky_state.set_ambient(out, ambient);
        matm_sky_state.set_day_ambient(out, dayAmbient);
        matm_sky_state.set_moon_light(out, moonLight);
        matm_sky_state.set_daylight(out, daylight);
        matm_sky_state.set_evening(out, evening);
        matm_sky_state.set_exposure(out, exposure);
        matm_sky_state.set_night_adaptation(out, nightAdaptation);
        matm_sky_state.set_painted(out, painted);
        matm_sky_state.set_aerosol(out, aerosol);
        matm_sky_state.set_zenith(out, 0, zenith.x);
        matm_sky_state.set_zenith(out, 1, zenith.y);
        matm_sky_state.set_zenith(out, 2, zenith.z);
        matm_sky_state.set_horizon(out, 0, horizon.x);
        matm_sky_state.set_horizon(out, 1, horizon.y);
        matm_sky_state.set_horizon(out, 2, horizon.z);
        matm_sky_state.set_clear_zenith(out, 0, clearZenith.x);
        matm_sky_state.set_clear_zenith(out, 1, clearZenith.y);
        matm_sky_state.set_clear_zenith(out, 2, clearZenith.z);
        matm_sky_state.set_clear_horizon(out, 0, clearHorizon.x);
        matm_sky_state.set_clear_horizon(out, 1, clearHorizon.y);
        matm_sky_state.set_clear_horizon(out, 2, clearHorizon.z);
        matm_sky_state.set_sky_color(out, 0, skyColor.x);
        matm_sky_state.set_sky_color(out, 1, skyColor.y);
        matm_sky_state.set_sky_color(out, 2, skyColor.z);
        matm_sky_state.set_clear_sky_color(out, 0, clearSkyColor.x);
        matm_sky_state.set_clear_sky_color(out, 1, clearSkyColor.y);
        matm_sky_state.set_clear_sky_color(out, 2, clearSkyColor.z);
        matm_sky_state.set_sunset_color(out, 0, sunsetColor.x);
        matm_sky_state.set_sunset_color(out, 1, sunsetColor.y);
        matm_sky_state.set_sunset_color(out, 2, sunsetColor.z);
        matm_sky_state.set_sunset_coverage(out, sunsetCoverage);
        matm_sky_state.set_sun_glow(out, 0, sunGlow.x);
        matm_sky_state.set_sun_glow(out, 1, sunGlow.y);
        matm_sky_state.set_sun_glow(out, 2, sunGlow.z);
        matm_sky_state.set_earth_shadow(out, 0, earthShadowColor.x);
        matm_sky_state.set_earth_shadow(out, 1, earthShadowColor.y);
        matm_sky_state.set_earth_shadow(out, 2, earthShadowColor.z);
        matm_sky_state.set_earth_shadow_height(out, earthShadowHeight);
        matm_sky_state.set_twilight_band(out, twilightBand);
        matm_sky_state.set_sun_direction(out, 0, sunDir.x);
        matm_sky_state.set_sun_direction(out, 1, sunDir.y);
        matm_sky_state.set_sun_direction(out, 2, sunDir.z);
        matm_sky_state.set_sun_color(out, 0, sunColor.x);
        matm_sky_state.set_sun_color(out, 1, sunColor.y);
        matm_sky_state.set_sun_color(out, 2, sunColor.z);
        matm_sky_state.set_sun_light(out, 0, sunLight.x);
        matm_sky_state.set_sun_light(out, 1, sunLight.y);
        matm_sky_state.set_sun_light(out, 2, sunLight.z);
        matm_sky_state.set_moon_direction(out, 0, moonDir.x);
        matm_sky_state.set_moon_direction(out, 1, moonDir.y);
        matm_sky_state.set_moon_direction(out, 2, moonDir.z);
        matm_sky_state.set_moon_phase(out, moonPhase);
        matm_sky_state.set_key_direction(out, 0, keyDir.x);
        matm_sky_state.set_key_direction(out, 1, keyDir.y);
        matm_sky_state.set_key_direction(out, 2, keyDir.z);
        matm_sky_state.set_key_light(out, 0, keyLight.x);
        matm_sky_state.set_key_light(out, 1, keyLight.y);
        matm_sky_state.set_key_light(out, 2, keyLight.z);
        matm_sky_state.set_key_is_moon(out, keyIsMoon ? 1 : 0);
        matm_sky_state.set_aureole(out, 0, aureole.x);
        matm_sky_state.set_aureole(out, 1, aureole.y);
        matm_sky_state.set_aureole(out, 2, aureole.z);
        matm_sky_state.set_aureole_width(out, aureoleWidth);
        matm_sky_state.set_sea_horizon(out, seaHorizon);
    }
}
