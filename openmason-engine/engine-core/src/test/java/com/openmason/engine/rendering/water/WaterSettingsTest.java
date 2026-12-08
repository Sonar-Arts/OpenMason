package com.openmason.engine.rendering.water;

import com.openmason.engine.rendering.CendaRender;
import org.junit.jupiter.api.BeforeEach;
import org.junit.jupiter.api.Test;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;

import static org.junit.jupiter.api.Assertions.assertArrayEquals;
import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertThrows;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;

/**
 * The water pass's GL-free half through the binding ({@code cx_water_settings_default}, {@code
 * cx_water_wave_phases}, {@code cx_water_wave_height}): the struct mirrors marshal field for field, and the wave
 * lattice is the function the vertex stage evaluates, anchored to the world at any origin.
 */
class WaterSettingsTest {

    @BeforeEach
    void needNative() {
        assumeTrue(CendaRender.isAvailable(), () -> "Cenda render unavailable: " + CendaRender.unavailableReason());
    }

    @Test
    void theDefaultsArriveFieldForField() {
        WaterSettings s = CendaRender.waterDefaults();
        assertEquals(5, s.waves.length);
        assertEquals(new WaterSettings.Wave(0.800f, 0.600f, 0.45f, 0.055f, 1.20f), s.waves[0]);
        assertEquals(new WaterSettings.Wave(0.148f, 0.989f, 1.60f, 0.015f, 2.60f), s.waves[4]);
        assertArrayEquals(new float[] {0.45f, 0.09f, 0.06f}, s.absorption);
        assertArrayEquals(new float[] {0.10f, 0.34f, 0.52f}, s.scatterColor);
        assertEquals(0.16f, s.scatterDensity);
        assertEquals(0.35f, s.scatterSun);
        assertEquals(1.333f, s.ior);
        assertEquals(0.07f, s.roughness);
        assertEquals(0.30f, s.farRoughness);
        assertEquals(14.0f, s.sunSpecular);
        assertEquals(0.035f, s.refractionStrength);
        assertEquals(1.0f, s.reflectionStrength);
        assertEquals(24, s.ssrSteps);
        assertEquals(96.0f, s.ssrDistance);
        assertEquals(0.35f, s.detailScale);
        assertEquals(0.22f, s.detailStrength);
        assertEquals(0.06f, s.detailSpeed);
        assertEquals(160.0f, s.detailFade);
        assertArrayEquals(new float[] {0.92f, 0.96f, 1.0f}, s.foamColor);
        assertEquals(0.55f, s.foamDepth);
        assertEquals(0.55f, s.foamStrength);
        assertEquals(0.45f, s.causticsStrength);
        assertEquals(0.55f, s.causticsScale);
        assertEquals(14.0f, s.causticsDepth);
        assertEquals(4096.0f, s.patternPeriod);
    }

    @Test
    void writingAndReadingTheStructRoundTrips() {
        WaterSettings s = CendaRender.waterDefaults();
        s.waves = new WaterSettings.Wave[] {new WaterSettings.Wave(0f, 1f, 2f, 3f, 4f)};
        s.ssrSteps = 7;
        s.foamColor[1] = 0.25f;
        s.patternPeriod = 512f;
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment struct = arena.allocate(WaterSettings.BYTES, 4);
            s.writeTo(struct);
            WaterSettings back = WaterSettings.readFrom(struct);
            assertArrayEquals(s.waves, back.waves);
            assertEquals(7, back.ssrSteps);
            assertEquals(0.25f, back.foamColor[1]);
            assertEquals(512f, back.patternPeriod);
            assertEquals(s.causticsDepth, back.causticsDepth);
        }
        s.waves = new WaterSettings.Wave[WaterSettings.MAX_WAVES + 1];
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment struct = arena.allocate(WaterSettings.BYTES, 4);
            assertThrows(IllegalArgumentException.class, () -> s.writeTo(struct));
        }
    }

    private static double wrap(double v) {
        double twoPi = 2.0 * Math.PI;
        v %= twoPi;
        if (v > Math.PI) v -= twoPi;
        if (v < -Math.PI) v += twoPi;
        return v;
    }

    /** A world point's wave argument is the same whichever render origin it is measured from. */
    @Test
    void theWaveLatticeIsAnchoredToTheWorldAtAnyOrigin() {
        WaterSettings s = CendaRender.waterDefaults();
        long[] bases = {0L, 12_288L, -(1L << 33), (1L << 40) + 512};
        for (long base : bases) {
            float[] a = CendaRender.waterWavePhases(s, base, -base);
            float[] b = CendaRender.waterWavePhases(s, base + 256, -base - 512);
            assertEquals(WaterSettings.MAX_WAVES, a.length);
            for (int i = 0; i < s.waves.length; i++) {
                WaterSettings.Wave w = s.waves[i];
                // Render (300, 100) from the first origin is (44, 612) from the second.
                double fromA = a[i] + (300.0 * w.dirX() + 100.0 * w.dirZ()) * w.wavenumber();
                double fromB = b[i] + (44.0 * w.dirX() + 612.0 * w.dirZ()) * w.wavenumber();
                assertEquals(0.0, wrap(fromA - fromB), 2e-3, "wave " + i + " at origin " + base);
            }
            for (int i = s.waves.length; i < a.length; i++) assertEquals(0f, a[i]);
        }
    }

    /** The host-side height is the sum the vertex stage evaluates from the origin's phases. */
    @Test
    void theHeightIsTheVertexStagesSum() {
        WaterSettings s = CendaRender.waterDefaults();
        long originX = 4096, originZ = -8192;
        float[] phase = CendaRender.waterWavePhases(s, originX, originZ);
        float time = 3.25f;
        double bound = 0;
        for (WaterSettings.Wave w : s.waves) bound += w.amplitude();
        for (int n = 0; n < 50; n++) {
            double rx = n * 1.7 - 40, rz = 25 - n * 0.9;
            double shader = 0;
            for (int i = 0; i < s.waves.length; i++) {
                WaterSettings.Wave w = s.waves[i];
                shader += w.amplitude() * Math.sin(
                    (rx * w.dirX() * w.wavenumber() + rz * w.dirZ() * w.wavenumber()) + phase[i] + time * w.speed());
            }
            float host = CendaRender.waterWaveHeight(s, originX + rx, originZ + rz, time);
            assertEquals(shader, host, 1e-3, "at render (" + rx + ", " + rz + ")");
            assertTrue(Math.abs(host) <= bound + 1e-5);
        }
    }
}
