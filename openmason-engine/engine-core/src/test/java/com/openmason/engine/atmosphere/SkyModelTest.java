package com.openmason.engine.atmosphere;

import com.openmason.engine.rendering.sky.SkyParams;
import org.joml.Vector3f;
import org.junit.jupiter.api.BeforeAll;
import org.junit.jupiter.api.Test;

import static org.junit.jupiter.api.Assertions.assertArrayEquals;
import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertFalse;
import static org.junit.jupiter.api.Assertions.assertThrows;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;

/**
 * The native sky model through its Java binding ({@code matm_sky_*}; OpenMason #125, #186): every setting reaches
 * its field, every field comes back in its place, refused values carry the native reason, and what reads the state
 * (the sky shader's parameters, the fog's frame) takes the right parts of it. The arithmetic itself is ctest
 * {@code atmosphere}'s. No GL context.
 */
class SkyModelTest {

    /** An equinox world of 1000-tick days, seen from 30 degrees north, with a ten-day month. */
    private static CelestialModel world;

    @BeforeAll
    static void requireNative() {
        assumeTrue(MasonAtmosphere.isAvailable(), () -> "Mason atmosphere unavailable: " + MasonAtmosphere.unavailableReason());
        CelestialSettings s = MasonAtmosphere.celestialDefaults();
        s.ticksPerDay = 1000;
        s.latitudeDeg = 30f;
        s.moonCycleDays = 10;
        s.moonEpochDays = 0.75;
        s.maxDay = 99;
        world = new CelestialModel(s);
    }

    private static final int SUNSET = 500, FULL_MOON_MIDNIGHT = 5 * 1000 + 750;

    /** No two values alike where a swap would not show. */
    private static SkySettings settings() {
        SkySettings s = new SkySettings();
        s.ambient = SkyTrack.of(SkyTrack.key(-60f, 0.1f), SkyTrack.key(0f, 0.3f, SkyTrack.Ease.LINEAR_SINE),
            SkyTrack.key(15f, 1f));
        s.zenith = SkyTrack.of(SkyTrack.key(-18f, 0f, 0f, 0f, SkyTrack.Ease.LINEAR),
            SkyTrack.key(10f, 0.5f, 0.8f, 0.9f, SkyTrack.Ease.SMOOTH));
        s.horizon = SkyTrack.of(SkyTrack.key(-18f, 0f, 0f, 0f, SkyTrack.Ease.LINEAR),
            SkyTrack.key(10f, 0.6f, 0.7f, 0.95f, SkyTrack.Ease.SMOOTH));
        s.moonlitZenith = new float[] {0.2f, 0.21f, 0.3f};
        s.moonlitHorizon = new float[] {0.31f, 0.32f, 0.4f};
        s.moonRiseLow = -0.05f;
        s.moonRiseHigh = 0.2f;
        s.exposure = SkyTrack.of(SkyTrack.key(-18f, SkySettings.stops(3f)),
            SkyTrack.key(-6f, SkySettings.stops(0.8f), SkyTrack.Ease.SMOOTH));
        s.moonlitExposure = SkySettings.stops(1.5f);
        s.daylight = new SkySettings.Ramp(0f, 10f);
        s.nightAdaptation = new SkySettings.Ramp(-4f, -12f);
        s.nightAmbient = 0.09f;
        s.moonAmbient = 0.13f;
        s.nightAmbientDeg = -18f;
        s.sunColorLow = new float[] {1f, 0.51f, 0.31f};
        s.sunColorGolden = new float[] {1f, 0.78f, 0.52f};
        s.sunColorHigh = new float[] {0.99f, 0.98f, 0.97f};
        s.sunGoldenY = 0.2f;
        s.sunWhiteY = 0.5f;
        s.sunFullY = 0.02f;
        s.keySwitchY = -0.05f;
        s.moonColor = new float[] {1f, 0.96f, 0.9f};
        s.moonKey = 0.6f;
        s.moonFullY = -0.105f;
        s.goldenSpanDeg = 30f;
        s.goldenCoverage = 0.65f;
        s.eveningCap = 0.15f;
        s.afterglow = new float[] {0.7f, 0.25f, 0.11f};
        s.afterglowWindow = SkySettings.Window.of(-14f, -5f, -2f, 10f);
        s.shadowRise = 1.5f;
        s.shadowMaxDeg = 20f;
        s.twilightBand = SkySettings.Window.of(0f, -1.5f, -8f, -16f);
        s.painted = SkySettings.Window.of(22f, 12f, -6f, -12f);
        s.aerosolDusk = 1.3f;
        s.aerosolDawn = 0.75f;
        s.aerosolFullX = 0.5f;
        return s;
    }

    private static void assertColor(float r, float g, float b, Vector3f actual, float eps) {
        assertArrayEquals(new float[] {r, g, b}, new float[] {actual.x, actual.y, actual.z}, eps, actual.toString());
    }

    @Test
    void theDayTheEveningAndTheNightComeBackFieldByField() {
        SkyModel model = new SkyModel(settings());
        SkyState noon = model.at(world.at(250));
        assertEquals(1f, noon.ambient(), 1e-6f);
        assertEquals(1f, noon.daylight());
        assertEquals(0.8f, noon.exposure(), 1e-6f);
        assertColor(0.5f, 0.8f, 0.9f, noon.zenith(), 1e-6f);
        assertColor(0.6f, 0.7f, 0.95f, noon.clearHorizon(), 1e-6f);
        assertColor(0.55f, 0.75f, 0.925f, noon.clearSkyColor(), 1e-6f);
        assertColor(0.99f, 0.98f, 0.97f, noon.sunLight(), 1e-6f);
        assertEquals(noon.sunDir(), noon.keyDir());
        assertFalse(noon.keyIsMoon());

        SkyState dusk = model.at(world.at(SUNSET));
        assertEquals(0.3f, dusk.dayAmbient(), 1e-4f);
        assertEquals(0.65f, dusk.sunsetCoverage(), 1e-4f);
        assertEquals(0.15f, dusk.evening(), 1e-6f);
        assertEquals(1f, dusk.painted());
        assertEquals(1.3f, dusk.aerosol(), 1e-6f);
        assertColor(1f, 0.42f, 0.18f, dusk.sunsetColor(), 1e-4f);
        assertColor(1f, 0.51f, 0.31f, dusk.sunColor(), 1e-3f);
        assertColor(0.4f, 0.8f * 0.4f * 0.51f, 0.5f * 0.4f * 0.31f, dusk.aureole(), 1e-3f);
        assertEquals(0.25f * 1.3f, dusk.aureoleWidth(), 1e-6f);
        assertTrue(dusk.sunGlow().x > dusk.sunGlow().y && dusk.sunGlow().y > dusk.sunGlow().z);

        CelestialState midnight = world.at(FULL_MOON_MIDNIGHT);
        SkyState night = model.at(midnight);
        assertEquals(1f, night.moonLight(), 1e-5f);
        assertEquals(0.5f, night.moonPhase(), 1e-5f);
        assertEquals(0.09f + 0.13f, night.ambient(), 1e-5f);
        assertEquals(0.1f, night.dayAmbient(), 1e-5f);
        assertEquals(1.5f, night.exposure(), 1e-4f);
        assertEquals(1f, night.nightAdaptation());
        assertColor(0.2f, 0.21f, 0.3f, night.zenith(), 1e-5f);
        assertColor(0.31f, 0.32f, 0.4f, night.horizon(), 1e-5f);
        assertTrue(night.keyIsMoon());
        assertColor(midnight.moonX(), midnight.moonY(), midnight.moonZ(), night.keyDir(), 0f);
        assertColor(0.6f, 0.6f * 0.96f, 0.6f * 0.9f, night.keyLight(), 1e-5f);
        assertEquals(3f, model.at(world.at(750)).exposure(), 1e-2f, "a moonless night is exposed more");
    }

    @Test
    void aClearVeilChangesNothingAndAnOvercastDimsWhatTheSunPaints() {
        SkyState sky = new SkyModel(settings()).at(world.at(SUNSET + 6));
        float[] grey = {0.6f, 0.62f, 0.67f}, luminance = {0.3f, 0.55f, 0.15f};
        SkyState clear = sky.veiled(new SkyVeil(0f, 0f, grey, luminance, 1f, -0.9f));
        assertEquals(-0.9f, clear.seaHorizon());
        // Every other field crosses the boundary both ways untouched.
        assertEquals(sky, withSeaHorizon(clear, 0f));

        SkyState storm = sky.veiled(new SkyVeil(0.5f, 1f, grey, luminance, 1f, -0.9f));
        Vector3f gold = sky.sunsetColor();
        float lum = 0.3f * gold.x + 0.55f * gold.y + 0.15f * gold.z;
        assertColor(0.6f * lum, 0.62f * lum, 0.67f * lum, storm.sunsetColor(), 1e-6f);
        assertEquals(0.5f * sky.twilightBand(), storm.twilightBand(), 1e-7f);
        assertEquals(0.5f * sky.aureole().x, storm.aureole().x, 1e-7f);
        assertEquals(sky.keyLight(), storm.keyLight(), "the light on the world is the host's to dim");
        IllegalArgumentException e = assertThrows(IllegalArgumentException.class,
            () -> sky.veiled(new SkyVeil(2f, 0f, grey, luminance, 1f, 0f)));
        assertTrue(e.getMessage().contains("overcast"), e.getMessage());
    }

    private static SkyState withSeaHorizon(SkyState s, float seaHorizon) {
        return new SkyState(s.ambient(), s.dayAmbient(), s.moonLight(), s.daylight(), s.evening(), s.exposure(),
            s.nightAdaptation(), s.painted(), s.aerosol(), s.zenith(), s.horizon(), s.clearZenith(), s.clearHorizon(),
            s.skyColor(), s.clearSkyColor(), s.sunsetColor(), s.sunsetCoverage(), s.sunGlow(), s.earthShadowColor(),
            s.earthShadowHeight(), s.twilightBand(), s.sunDir(), s.sunColor(), s.sunLight(), s.moonDir(),
            s.moonPhase(), s.keyDir(), s.keyLight(), s.keyIsMoon(), s.aureole(), s.aureoleWidth(), seaHorizon);
    }

    @Test
    void settingsOutsideTheirRangesAreRefusedWithTheNativeReason() {
        SkySettings s = settings();
        s.goldenSpanDeg = 0f;
        SkyModel model = new SkyModel(s);
        IllegalArgumentException e = assertThrows(IllegalArgumentException.class, () -> model.at(world.at(0)));
        assertTrue(e.getMessage().contains("golden_span_deg"), e.getMessage());
        s.goldenSpanDeg = 30f;
        assertThrows(IllegalArgumentException.class, () -> model.at(world.at(0)), "the settings were copied");
    }

    @Test
    void theSkyShaderAndTheFogReadTheSameState() {
        CelestialState moment = world.at(SUNSET + 6);
        SkyState sky = new SkyModel(settings()).at(moment)
            .veiled(new SkyVeil(0.25f, 0.5f, new float[] {0.6f, 0.62f, 0.67f}, new float[] {0.3f, 0.55f, 0.15f}, 1f, -0.02f));
        SkyParams p = SkyParams.of(sky, moment, 12f, 0.5f, 1f);
        assertEquals(sky.clearZenith(), p.zenithColor());
        assertEquals(sky.clearHorizon(), p.horizonColor());
        assertEquals(-0.02f, p.seaHorizon());
        assertEquals(moment.skyAngle(), p.skyAngle());
        assertColor(moment.poleX(), moment.poleY(), moment.poleZ(), p.celestialPole(), 0f);
        assertEquals(sky.painted(), p.paintedSky());

        FogFrame f = new FogFrame();
        f.sky(sky);
        assertEquals(p.exposure(), f.exposure);
        assertEquals(p.sunsetCoverage(), f.sunsetCoverage);
        assertEquals(p.twilightBand(), f.twilightBand);
        assertEquals(p.earthShadowHeight(), f.earthShadowHeight);
        assertColor(f.sunsetGold[0], f.sunsetGold[1], f.sunsetGold[2], p.sunsetColor(), 0f);
        assertColor(f.earthShadow[0], f.earthShadow[1], f.earthShadow[2], p.earthShadowColor(), 0f);
        assertColor(f.color[0], f.color[1], f.color[2], sky.clearSkyColor(), 0f);
        assertColor(f.aureole[0], f.aureole[1], f.aureole[2], sky.aureole(), 0f);
        assertEquals(sky.aureoleWidth(), f.aureoleWidth);
    }

    @Test
    void theGoldLiesLowTowardTheSun() {
        Vector3f sun = new Vector3f(1f, 0f, 0f);
        assertEquals(1f, SkyModel.sunsetWeight(0.6f, sun, sun), 1e-6f);
        assertEquals(0f, SkyModel.sunsetWeight(0.6f, new Vector3f(-1f, 0f, 0f), sun), 1e-6f);
        assertTrue(SkyModel.sunsetWeight(0.6f, new Vector3f(0f, 1f, 0f), sun) < 0.01f);
        assertEquals(0f, SkyModel.seaHorizon(-5f, 100f));
        assertEquals(-Math.sqrt(0.5), SkyModel.seaHorizon(100f, 100f), 1e-6);
    }
}
