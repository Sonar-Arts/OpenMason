package com.openmason.engine.atmosphere;

import org.junit.jupiter.api.BeforeAll;
import org.junit.jupiter.api.Test;

import static org.junit.jupiter.api.Assertions.assertArrayEquals;
import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertFalse;
import static org.junit.jupiter.api.Assertions.assertThrows;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;

/**
 * The celestial half of the native atmosphere through its Java binding ({@code matm_celestial_*},
 * {@code matm_clock_*}, {@code matm_track_*}, {@code matm_sky_at}; OpenMason #125): the structs cross the boundary
 * intact, refused values come back as {@link IllegalArgumentException} with the native reason, and the model does
 * what its header says for a world that is no game's (the arithmetic itself is ctest {@code atmosphere}'s).
 * No GL context.
 */
class CelestialModelTest {

    @BeforeAll
    static void requireNative() {
        assumeTrue(MasonAtmosphere.isAvailable(), () -> "Mason atmosphere unavailable: " + MasonAtmosphere.unavailableReason());
    }

    /** A world of 1000-tick days seen from 30 degrees north, with a ten-day month. */
    private static CelestialSettings world() {
        CelestialSettings s = MasonAtmosphere.celestialDefaults();
        s.ticksPerDay = 1000;
        s.dayLengthSeconds = 100f;
        s.latitudeDeg = 30f;
        s.moonCycleDays = 10;
        s.moonEpochDays = 0.75;
        s.maxDay = 99;
        return s;
    }

    @Test
    void theDefaultsAreAPlainWorldAndCrossTheBoundaryIntact() {
        CelestialSettings d = MasonAtmosphere.celestialDefaults();
        assertEquals(24000, d.ticksPerDay);
        assertEquals(0f, d.declinationDeg);
        assertEquals(0f, d.twilightDilation);
        CelestialSettings back = new CelestialModel(world()).settings();
        assertEquals(1000, back.ticksPerDay);
        assertEquals(100f, back.dayLengthSeconds);
        assertEquals(30f, back.latitudeDeg);
        assertEquals(10.0, back.moonCycleDays);
        assertEquals(0.75, back.moonEpochDays);
        assertEquals(99, back.maxDay);
        assertEquals(99_999, new CelestialModel(world()).maxTotalTicks());
    }

    @Test
    void settingsOutsideTheirRangesAreRefusedWithTheNativeReason() {
        CelestialSettings s = world();
        s.ticksPerDay = 0;
        IllegalArgumentException e = assertThrows(IllegalArgumentException.class, () -> new CelestialModel(s));
        assertTrue(e.getMessage().contains("ticks_per_day"), e.getMessage());
        CelestialSettings polar = world();
        polar.latitudeDeg = 90f;
        assertThrows(IllegalArgumentException.class, () -> new CelestialModel(polar));
    }

    @Test
    void theSunRisesEastCulminatesSouthAndSetsWest() {
        CelestialModel model = new CelestialModel(world());
        CelestialState rise = model.at(0);
        assertEquals(-1f, rise.sunX(), 1e-6f);
        assertEquals(0f, rise.sunElevationDeg(), 1e-4f);
        CelestialState noon = model.at(250);
        assertEquals(60f, noon.sunElevationDeg(), 1e-3f);
        assertTrue(noon.sunZ() > 0f);
        assertEquals(0f, noon.skyAngle(), 1e-6f);
        CelestialState set = model.at(3 * 1000 + 500);
        assertEquals(1f, set.sunX(), 1e-6f);
        assertEquals(3, set.day());
        assertEquals(500, set.tick());
        assertEquals(0.5f, set.dayProgress());
        // The pure functions agree with the state.
        assertArrayEquals(new float[] {noon.sunX(), noon.sunY(), noon.sunZ()}, model.direction(0.25f));
        assertEquals(noon.skyAngle(), model.skyAngle(0.25f));
        assertArrayEquals(new float[] {noon.poleX(), noon.poleY(), noon.poleZ()}, model.pole());
        assertEquals(0.5f, model.pole()[1], 1e-6f);
        assertThrows(IllegalArgumentException.class, () -> model.at(-1));
    }

    @Test
    void aDeclinationGivesTheWorldSeasons() {
        CelestialSettings summer = world();
        summer.declinationDeg = 20f;
        assertEquals(80f, new CelestialModel(summer).at(250).sunElevationDeg(), 1e-3f);
        CelestialSettings winter = world();
        winter.declinationDeg = -20f;
        assertEquals(40f, new CelestialModel(winter).at(250).sunElevationDeg(), 1e-3f);
    }

    @Test
    void theMoonLagsTheSunByItsPhase() {
        CelestialModel model = new CelestialModel(world());
        // Day 5's midnight is full moon: opposite the sun, as bright as it gets.
        CelestialState full = model.at(5 * 1000 + 750);
        assertEquals(0.5f, full.moonPhase(), 1e-6f);
        assertEquals(0.5f, model.moonPhase(5, 750), 1e-6f);
        assertEquals(-1f, full.sunX() * full.moonX() + full.sunY() * full.moonY() + full.sunZ() * full.moonZ(), 1e-5f);
        assertEquals(1f, full.moonBrightness(), 1e-5f);
        assertEquals(1f, full.moonIlluminated(), 1e-6f);
        assertEquals((float) Math.PI, full.moonElongation(), 1e-6f);
        assertEquals(1f, MasonAtmosphere.moonBrightness(0.5f), 1e-5f);
        assertEquals(0.5f, MasonAtmosphere.moonIlluminated(0.25f), 1e-6f);
        assertEquals((float) (Math.PI / 2), MasonAtmosphere.moonElongation(0.25f), 1e-6f);
        // The opposition surge: a quarter moon is about a tenth of a full one.
        assertTrue(MasonAtmosphere.moonBrightness(0.25f) < 0.15f);
    }

    @Test
    void theClockCarriesFractionsOfATickAndKeepsItsRange() {
        CelestialModel model = new CelestialModel(world());
        CelestialClock clock = new CelestialClock(model, 0);
        // 10 ticks a second: 1000 steps of a hundredth of a tick's time each.
        for (int i = 0; i < 1000; i++) clock.advance(0.001f);
        assertTrue(clock.total() == 9 || clock.total() == 10, "total " + clock.total());
        clock.set(990);
        clock.advance(2f);
        assertEquals(1010, clock.total());
        clock.frozen(true);
        assertTrue(clock.frozen());
        clock.advance(50f);
        assertEquals(1010, clock.total());
        clock.frozen(false);
        clock.speed(3f);
        assertEquals(3f, clock.speed());
        clock.advance(1f);
        assertEquals(1040, clock.total());
        clock.setTimeOfDay(-1);
        assertEquals(1999, clock.total());
        assertThrows(IllegalArgumentException.class, () -> clock.advance(Float.NaN));
        assertThrows(IllegalArgumentException.class, () -> clock.advance(-1f));
        assertThrows(IllegalArgumentException.class, () -> clock.speed(-1f));
        assertThrows(IllegalArgumentException.class, () -> clock.speed(Float.NaN));
        assertThrows(IllegalArgumentException.class, () -> clock.set(100_000));
        assertThrows(IllegalArgumentException.class, () -> clock.set(-1));
        assertThrows(IllegalArgumentException.class, () -> new CelestialClock(model, -5));
        clock.speed(1f);
        clock.set(99_999);
        assertThrows(IllegalArgumentException.class, () -> clock.advance(1f));
        assertEquals(99_999, clock.total());
        assertFalse(clock.frozen());
    }

    @Test
    void aFollowingClockConvergesOnItsAuthority() {
        CelestialClock clock = new CelestialClock(new CelestialModel(world()), 100);
        clock.nudgeTo(120, 50, 0.25f);
        assertEquals(105, clock.total());
        clock.nudgeTo(600, 50, 0.25f); // too far: snaps
        assertEquals(600, clock.total());
        clock.set(990);
        clock.nudgeTo(1010, 50, 0.5f); // across midnight, forward
        assertEquals(1000, clock.total());
        assertThrows(IllegalArgumentException.class, () -> clock.nudgeTo(-1, 50, 0.25f));
    }

    @Test
    void aTrackEvaluatesItsEases() {
        SkyTrack track = SkyTrack.of(
            SkyTrack.key(-10f, 0f, 1f, 2f, SkyTrack.Ease.LINEAR),
            SkyTrack.key(0f, 1f, 2f, 4f, SkyTrack.Ease.LINEAR),
            SkyTrack.key(10f, 3f, 2f, 0f, SkyTrack.Ease.SMOOTH));
        assertArrayEquals(new float[] {0f, 1f, 2f}, track.eval(-90f));
        assertArrayEquals(new float[] {0.5f, 1.5f, 3f}, track.eval(-5f), 1e-6f);
        assertArrayEquals(new float[] {2f, 2f, 2f}, track.eval(5f), 1e-6f);
        assertArrayEquals(new float[] {3f, 2f, 0f}, track.eval(90f));
        SkyTrack sine = SkyTrack.of(SkyTrack.key(0f, 0f), SkyTrack.key(90f, 1f, SkyTrack.Ease.LINEAR_SINE));
        assertEquals(0.5f, sine.eval(30f)[0], 1e-6f);
        assertThrows(IllegalArgumentException.class, () -> SkyTrack.of());
        assertThrows(IllegalArgumentException.class,
            () -> SkyTrack.of(SkyTrack.key(1f, 0f), SkyTrack.key(1f, 1f)));
    }

    @Test
    void theSkyCurvesFollowTheSunAndBrightenUnderTheMoon() {
        CelestialModel model = new CelestialModel(world());
        SkyTrack ramp = SkyTrack.of(
            SkyTrack.key(-18f, 0f, 0f, 0f, SkyTrack.Ease.LINEAR),
            SkyTrack.key(10f, 0.5f, 0.8f, 0.9f, SkyTrack.Ease.SMOOTH));
        SkyCurves curves = new SkyCurves(
            SkyTrack.of(SkyTrack.key(-60f, 0.1f), SkyTrack.key(0f, 0.3f, SkyTrack.Ease.LINEAR_SINE),
                SkyTrack.key(15f, 1f)),
            ramp, ramp, new float[] {0.2f, 0.2f, 0.3f}, new float[] {0.3f, 0.3f, 0.4f}, -0.05f, 0.2f);
        SkyCurves.Light noon = curves.at(model.at(250));
        assertEquals(1f, noon.ambient(), 1e-6f);
        assertArrayEquals(new float[] {0.5f, 0.8f, 0.9f}, noon.zenith(), 1e-6f);
        SkyCurves.Light fullMoon = curves.at(model.at(5 * 1000 + 750));
        assertEquals(1f, fullMoon.moonLight(), 1e-5f);
        assertArrayEquals(new float[] {0.2f, 0.2f, 0.3f}, fullMoon.zenith(), 1e-5f);
        assertArrayEquals(new float[] {0.3f, 0.3f, 0.4f}, fullMoon.horizon(), 1e-5f);
        assertEquals(0.1f, fullMoon.ambient(), 1e-5f);
        SkyCurves.Light newMoon = curves.at(model.at(750));
        assertEquals(0f, newMoon.moonLight(), 1e-3f);
        assertEquals(0f, newMoon.zenith()[2], 1e-3f);
        assertThrows(IllegalArgumentException.class,
            () -> new SkyCurves(ramp, ramp, ramp, new float[3], new float[3], 0.5f, 0.2f));
    }
}
