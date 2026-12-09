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
        float[] b = MasonAtmosphere.fogBlock(s, f);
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
        b = MasonAtmosphere.fogBlock(s, f);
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
        IllegalArgumentException e = assertThrows(IllegalArgumentException.class, () -> MasonAtmosphere.fogBlock(s, f));
        assertTrue(e.getMessage().contains("exposure"), e.getMessage());
        FogFrame ok = clearDay();
        s.layers[0].falloffAbove = 0f;
        assertThrows(IllegalArgumentException.class, () -> MasonAtmosphere.fogBlock(s, ok));
        assertThrows(IllegalArgumentException.class, () -> MasonAtmosphere.fogEval(s, ok, 1f, 1f, 1f));
        assertThrows(IllegalArgumentException.class, () -> MasonAtmosphere.fogLayerDepth(s, ok, 1f, 1f, 1f));
    }
}
