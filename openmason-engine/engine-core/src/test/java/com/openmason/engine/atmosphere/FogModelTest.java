package com.openmason.engine.atmosphere;

import org.junit.jupiter.api.BeforeAll;
import org.junit.jupiter.api.Test;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertThrows;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;

/**
 * The fog model's closed form through its Java binding ({@code matm_fog_settings_default}, {@code matm_fog_block},
 * {@code matm_fog_eval}, {@code matm_fog_layer_depth}; OpenMason #125): the settings and the frame cross the
 * boundary intact (every field lands in its row of the block) and the model does what its header says. The
 * arithmetic against a numeric integral is ctest {@code atmosphere}'s; the shader against this is
 * {@link FogBlockGlTest}. No GL context.
 */
class FogModelTest {

    @BeforeAll
    static void requireNative() {
        assumeTrue(MasonAtmosphere.isAvailable(), () -> "Mason atmosphere unavailable: " + MasonAtmosphere.unavailableReason());
    }

    private static FogSettings haze() {
        FogSettings s = MasonAtmosphere.fogDefaults();
        s.layers[0].density = 0.004f;
        s.layers[0].baseHeight = 64f;
        s.layers[0].falloffAbove = 1f / 40f;
        s.layers[0].falloffBelow = 1f / 10f;
        return s;
    }

    private static FogFrame clearDay() {
        FogFrame f = new FogFrame();
        f.eyeHeight = 80f;
        f.color[0] = 0.6f;
        f.color[1] = 0.8f;
        f.color[2] = 0.9f;
        return f;
    }

    @Test
    void theDefaultsHaveNoFogInThem() {
        FogSettings d = MasonAtmosphere.fogDefaults();
        for (FogSettings.Layer layer : d.layers) {
            assertEquals(0f, layer.density);
            assertEquals(1f, layer.maxOpacity);
            assertTrue(layer.falloffAbove > 0f && layer.falloffBelow > 0f);
        }
        assertEquals(1f, d.hazeTint[0]);
        assertEquals(0f, d.startDistance);
        float[] r = MasonAtmosphere.fogEval(d, clearDay(), 5000f, 10f, 0f);
        assertEquals(1f, r[0]);
        assertEquals(0f, r[1]);
    }

    @Test
    void everyFieldLandsInItsRowOfTheBlock() {
        FogSettings s = haze();
        s.layers[1].density = 0.001f;
        s.layers[1].baseHeight = 100f;
        s.layers[1].falloffAbove = 0.5f;
        s.layers[1].falloffBelow = 0.25f;
        s.layers[1].maxOpacity = 0.75f;
        s.hazeTint[0] = 0.9f;
        s.hazeTint[1] = 0.8f;
        s.hazeTint[2] = 0.7f;
        s.startDistance = 48f;
        FogFrame f = clearDay();
        f.eye[0] = 1f;
        f.eye[1] = 2f;
        f.eye[2] = 3f;
        f.distanceStart = 10f;
        f.distanceEnd = 20f;
        f.exposure = 0.82f;
        f.hazeScale = 2f;
        f.sunDirection[0] = 0f;
        f.sunDirection[1] = 0.6f;
        f.sunDirection[2] = 0.8f;
        f.sunsetCoverage = 0.4f;
        f.sunsetGold[0] = 0.5f;
        f.sunsetGold[1] = 0.25f;
        f.sunsetGold[2] = 0.125f;
        f.twilightBand = 0.3f;
        f.earthShadow[0] = 0.11f;
        f.earthShadow[1] = 0.12f;
        f.earthShadow[2] = 0.13f;
        f.earthShadowHeight = 0.2f;
        f.aureole[0] = 0.31f;
        f.aureole[1] = 0.32f;
        f.aureole[2] = 0.33f;
        f.aureoleWidth = 0.4f;
        f.mediumColor[0] = 0.41f;
        f.mediumColor[1] = 0.42f;
        f.mediumColor[2] = 0.43f;
        f.mediumDensity = 0.05f;
        f.mediumDepth = 20f;
        float[] b = MasonAtmosphere.fogBlock(s, f, null);
        assertEquals(MasonAtmosphere.FOG_BLOCK_FLOATS, b.length);
        float[] expected = {
            1f, 2f, 3f, 48f,                 // mfEye
            10f, 20f, 0f, 0.82f,             // mfDistance
            0.6f, 0.8f, 0.9f, 1f,            // mfColor (mixes on screen)
            0.008f, 16f, 1f / 40f, 0.1f,     // mfLayerA: density x haze scale, eye above the base
            0.002f, -20f, 0.5f, 0.25f,       // mfLayerB
            0f, 0.25f, 1f, 1f,               // mfLayerLimit
            0.9f, 0.8f, 0.7f, 0f,            // mfHazeTint
            0f, 0.6f, 0.8f, 0.4f,            // mfSun
            0f, 1f, 0.3f, 0.2f,              // mfSunFlat: due south
            0.5f, 0.25f, 0.125f, 0.5f,       // mfSunsetGold + its strength
            0.11f, 0.12f, 0.13f, 0.4f,       // mfEarthShadow + the aureole's width
            0.31f, 0.32f, 0.33f, 0f,         // mfAureole
            0.41f, 0.42f, 0.43f, 0.05f,      // mfMedium
        };
        for (int i = 0; i < expected.length; i++) assertEquals(expected[i], b[i], 1e-6f, "block float " + i);
        float veil = (float) Math.exp(-1.0);
        assertEquals(veil, b[55], 1e-6f);
        assertEquals(0.41f * (1f - veil), b[52], 1e-6f);
        assertEquals(20f, b[56]);
        f.flags = FogFrame.SPHERICAL | FogFrame.SCENE_MIX;
        b = MasonAtmosphere.fogBlock(s, f, null);
        assertEquals(1f, b[6]);
        assertEquals(0f, b[11]);
    }

    @Test
    void hazePoolsAtItsBaseAndLeavesPeaksAndCavesClear() {
        FogSettings s = haze();
        FogFrame f = clearDay();
        f.eyeHeight = 64f;
        float low = MasonAtmosphere.fogLayerDepth(s, f, 1000f, 0f, 0f);
        assertEquals(4f, low, 1e-3f); // density x distance along the base
        f.eyeHeight = 64f + 200f;
        assertTrue(MasonAtmosphere.fogLayerDepth(s, f, 1000f, 0f, 0f) < 0.01f * low);
        f.eyeHeight = 64f - 100f;
        assertTrue(MasonAtmosphere.fogLayerDepth(s, f, 1000f, 0f, 0f) < 0.001f * low);
        // Nothing nearer than the start distance is touched.
        s.startDistance = 100f;
        f.eyeHeight = 64f;
        assertEquals(0f, MasonAtmosphere.fogLayerDepth(s, f, 60f, 0f, 0f));
        assertEquals(1f, MasonAtmosphere.fogEval(s, f, 60f, 0f, 0f)[0]);
        assertEquals(3.6f, MasonAtmosphere.fogLayerDepth(s, f, 1000f, 0f, 0f), 1e-3f);
    }

    @Test
    void theAirScattersTheHorizonsOwnColour() {
        FogSettings s = haze();
        FogFrame f = clearDay();
        float[] r = MasonAtmosphere.fogEval(s, f, 400f, 20f, 0f);
        float t = r[0];
        assertTrue(t > 0.2f && t < 0.9f, "transmittance " + t);
        for (int c = 0; c < 3; c++) assertEquals(f.color[c] * (1f - t), r[1 + c], 1e-5f);
        // In the evening the air toward the sun is gold, and opposite it still the clear sky's.
        f.sunDirection[0] = 1f;
        f.sunDirection[1] = 0f;
        f.sunsetGold[0] = 1f;
        f.sunsetGold[1] = 0.42f;
        f.sunsetGold[2] = 0.18f;
        f.sunsetCoverage = 0.3f;
        float[] sunward = MasonAtmosphere.fogEval(s, f, 5000f, 0f, 0f);
        float[] away = MasonAtmosphere.fogEval(s, f, -5000f, 0f, 0f);
        assertEquals(0.18f * (1f - sunward[0]), sunward[3], 1e-4f);
        assertEquals(f.color[2] * (1f - away[0]), away[3], 1e-4f);
    }

    @Test
    void refusedValuesNameTheirField() {
        FogSettings s = haze();
        FogFrame f = clearDay();
        f.exposure = 0f;
        IllegalArgumentException e = assertThrows(IllegalArgumentException.class, () -> MasonAtmosphere.fogBlock(s, f, null));
        assertTrue(e.getMessage().contains("exposure"), e.getMessage());
        FogFrame ok = clearDay();
        s.layers[0].falloffAbove = 0f;
        assertThrows(IllegalArgumentException.class, () -> MasonAtmosphere.fogBlock(s, ok, null));
        assertThrows(IllegalArgumentException.class, () -> MasonAtmosphere.fogEval(s, ok, 1f, 1f, 1f));
        assertThrows(IllegalArgumentException.class, () -> MasonAtmosphere.fogLayerDepth(s, ok, 1f, 1f, 1f));
    }

    /** A wood of fog round (0, 0), 200 blocks across, on ground that climbs toward +X. */
    static void wood(FogMap.Cells cells) {
        for (long z = cells.z(); z < cells.z() + cells.height(); z++) {
            for (long x = cells.x(); x < cells.x() + cells.width(); x++) {
                double wx = (x + 0.5) * 8, wz = (z + 0.5) * 8;
                float coverage = (float) Math.clamp((100 - Math.hypot(wx, wz)) / 30 + 0.5, 0, 1);
                cells.put(coverage, (float) (70 + wx * 0.06 + 3 * Math.sin(wz / 20)));
            }
        }
    }

    static FogSettings groundFog() {
        FogSettings s = MasonAtmosphere.fogDefaults();
        s.ground.density = 0.08f;
        s.ground.depth = 10f;
        s.ground.below = 6f;
        s.ground.haze = 24f;
        return s;
    }

    static FogFrame night(double x, float y, double z) {
        FogFrame f = clearDay();
        f.eyeX = x;
        f.eyeHeight = y;
        f.eyeZ = z;
        f.groundColor[0] = 0.10f;
        f.groundColor[1] = 0.11f;
        f.groundColor[2] = 0.13f;
        f.groundStrength = 0.5f;
        return f;
    }

    @Test
    void theGroundFogCrossesTheBoundary() {
        FogSettings s = groundFog();
        FogFrame f = night(10.5, 73f, -20.25);
        try (FogMap map = new FogMap(64, 8f)) {
            assertEquals(16f, map.slack());
            assertEquals(0f, MasonAtmosphere.fogBlock(s, f, map)[63], "an empty map has no fog");
            int[] asked = {0};
            map.move(-31, -35, cells -> {
                asked[0] += cells.width() * cells.height();
                wood(cells);
            });
            assertEquals(64 * 64, asked[0]);
            map.move(-31, -34, cells -> {
                asked[0] += cells.width() * cells.height();
                wood(cells);
            });
            assertEquals(65 * 64, asked[0], "one row was new");

            float[] b = MasonAtmosphere.fogBlock(s, f, map);
            assertEquals(0.10f, b[60]);
            assertEquals(0.11f, b[61]);
            assertEquals(0.13f, b[62]);
            assertEquals(0.04f, b[63], 1e-7f);
            assertEquals(10f, b[67]);
            assertEquals(6f, b[71]);
            assertEquals(10.5f / 512f, b[72], 1e-6f);
            assertEquals(1f - 20.25f / 512f, b[73], 1e-6f);
            assertEquals(24f, b[77]);
            assertEquals(FogMap.REACH * 512f, b[78]);
            assertEquals(1f / 8f, b[79]);

            float[] through = MasonAtmosphere.fogGroundEval(s, f, map, 0f, 0f, 1f, 60f);
            assertTrue(through[0] > 0.05f && through[0] < 0.5f, "60 blocks through the wood: " + through[0]);
            assertEquals(0.13f * (1f - through[0]), through[3], 1e-6f);
            assertEquals(1f, MasonAtmosphere.fogGroundEval(s, f, null, 0f, 0f, 1f, 60f)[0]);
            f.groundStrength = 0f;
            assertEquals(1f, MasonAtmosphere.fogGroundEval(s, f, map, 0f, 0f, 1f, 60f)[0]);

            assertThrows(IllegalArgumentException.class, () -> map.move(-20, -34, cells -> cells.put(2f, 70f)));
            map.restart(-31, -34, cells -> { }); // another world, without any
            f.groundStrength = 1f;
            assertEquals(0f, MasonAtmosphere.fogBlock(s, f, map)[63]);
        }
        assertThrows(IllegalArgumentException.class, () -> new FogMap(2, 8f));
    }
}
