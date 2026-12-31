package com.openmason.engine.rendering.lighting;

import com.openmason.engine.abi.LightsAbi;

import org.junit.jupiter.api.Test;

import static org.junit.jupiter.api.Assertions.assertArrayEquals;
import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertNotNull;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;

/** {@link MasonLights} against the library: the handshake, the documented defaults, and values that cross the boundary whole. */
class MasonLightsBindingTest {

    private static void requireNative() {
        assumeTrue(MasonLights.isAvailable(), () -> "Mason lights unavailable: " + MasonLights.unavailableReason());
    }

    @Test
    void theHandshakeAndTheDocumentedDefaults() {
        requireNative();
        assertEquals(LightsAbi.MLT_ABI_VERSION, MasonLights.abiVersion());
        assertEquals(new MasonLights.SelectSettings(16, 1008, 64f), MasonLights.SelectSettings.defaults());
        MasonLights.SunSettings sun = MasonLights.SunSettings.defaults();
        assertEquals(3, sun.cascades());
        assertArrayEquals(new int[]{1, 2, 4}, java.util.Arrays.copyOf(sun.interval(), 3));
        assertArrayEquals(new int[]{0, 1, 2}, java.util.Arrays.copyOf(sun.phase(), 3));
        assertEquals(0.05f, sun.staleMoveFraction(), 1e-6f);
        assertEquals(1f, sun.staleMoveMin(), 1e-6f);
        assertEquals(0.999f, sun.staleTurnDot(), 1e-6f);
        assertEquals(0.02f, sun.fadeStart(), 1e-6f);
        assertEquals(0.10f, sun.fadeRange(), 1e-6f);
        assertEquals(0.99f, sun.keyJumpDot(), 1e-6f);
        assertNotNull(MasonLights.PointShadowSettings.defaults());
    }

    @Test
    void thePulseIsEasedAndTheIntensityStartsAtItsFloor() {
        requireNative();
        assertEquals(0f, MasonLights.pulse(0f, 2f));
        assertEquals(1f, MasonLights.pulse(1f, 2f));
        assertEquals(0.25f, MasonLights.intensity(0f, 2f, 0.25f));
        assertEquals(1f, MasonLights.intensity(1f, 2f, 0.25f));
    }

    @Test
    void selectionIsNearestFirstAndCrossesTheBoundaryIntact() {
        requireNative();
        try (MasonLights.Selector selector = MasonLights.Selector.create()) {
            selector.add(3, 0, 0, 0, 0, 0, 0, 0);
            selector.add(1, 0, 0, 0, 0, 0, 0, 0);
            selector.add(0, 2, 0, 0, 0, 0, 0, 0);
            int n = selector.select(MasonLights.SelectSettings.defaults(), 0, 0, 0, 0);
            assertEquals(3, n);
            assertEquals(1, selector.candidate(0));
            assertEquals(2, selector.candidate(1));
            assertEquals(0, selector.candidate(2));
            assertEquals(1f, selector.distanceSq(0));
            assertEquals(4f, selector.distanceSq(1));
            assertEquals(9f, selector.distanceSq(2));
            assertTrue(selector.near(0) && selector.near(1) && selector.near(2));
        }
    }

    @Test
    void aPackedNearLightLandsInItsRowsOfTheBlock() {
        requireNative();
        try (MasonLights.LightBuffer lights = MasonLights.LightBuffer.create()) {
            lights.add(10.5, 64, -3, 1f, 0.5f, 0.25f, 2f, 1f, 1f, 0f, false);
            float[] block = new float[MasonLights.BLOCK_FLOATS];
            MasonLights.pack(lights, 8, 0, 0, 12f, 3f, 0.1f, 0.6f, true, false, block);
            assertEquals(1, Float.floatToRawIntBits(block[0]), "header.x = near count");
            assertEquals(0, Float.floatToRawIntBits(block[1]), "header.y = far count");
            assertEquals(1, Float.floatToRawIntBits(block[2]), "header.z = shadows");
            assertEquals(0, Float.floatToRawIntBits(block[3]), "header.w = bounce");
            assertEquals(3f, block[4], "look.x = soft cap");
            assertEquals(0.1f, block[5], "look.y = night ambient");
            assertEquals(0.6f, block[6], "look.z = day ambient");
            assertArrayEquals(new float[]{2.5f, 64f, -3f, 12f}, java.util.Arrays.copyOfRange(block, 8, 12),
                "nearPos[0] = render position, radius");
            int nearColor = 8 + 4 * MasonLights.MAX_NEAR;
            assertArrayEquals(new float[]{2f, 1f, 0.5f}, java.util.Arrays.copyOfRange(block, nearColor, nearColor + 3),
                "nearColor[0] = color * peak * intensity");
            assertEquals(0, lights.slot(0));
            assertEquals(0f, lights.pulse(0));
        }
    }
}
