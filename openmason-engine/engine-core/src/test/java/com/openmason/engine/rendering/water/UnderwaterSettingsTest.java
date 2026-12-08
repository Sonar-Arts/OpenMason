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
 * The underwater pass's GL-free half through the binding ({@code cx_underwater_settings_default}, {@code
 * cx_underwater_fog}): the struct mirror marshals field for field, and the fog is the gradual, depth-aware model
 * the pass shades with.
 */
class UnderwaterSettingsTest {

    @BeforeEach
    void needNative() {
        assumeTrue(CendaRender.isAvailable(), () -> "Cenda render unavailable: " + CendaRender.unavailableReason());
    }

    @Test
    void theDefaultsArriveFieldForField() {
        UnderwaterSettings s = CendaRender.underwaterDefaults();
        assertArrayEquals(new float[] {0.14f, 0.045f, 0.028f}, s.extinction);
        assertArrayEquals(new float[] {0.06f, 0.30f, 0.48f}, s.scatterColor);
        assertEquals(0.058f, s.depthFalloff);
        assertEquals(0.06f, s.minLight);
        assertEquals(0.6f, s.causticsStrength);
        assertEquals(0.55f, s.causticsScale);
        assertEquals(16.0f, s.causticsDepth);
        assertEquals(0.35f, s.shaftStrength);
        assertEquals(12, s.shaftSteps);
        assertEquals(40.0f, s.shaftDistance);
        assertEquals(0.22f, s.shaftScale);
        assertEquals(0.0025f, s.distortion);
        assertEquals(4096.0f, s.patternPeriod);
    }

    @Test
    void writingAndReadingTheStructRoundTrips() {
        UnderwaterSettings s = CendaRender.underwaterDefaults();
        s.shaftSteps = 5;
        s.scatterColor[2] = 0.9f;
        s.patternPeriod = 256f;
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment struct = arena.allocate(UnderwaterSettings.BYTES, 4);
            s.writeTo(struct);
            UnderwaterSettings back = UnderwaterSettings.readFrom(struct);
            assertEquals(5, back.shaftSteps);
            assertEquals(0.9f, back.scatterColor[2]);
            assertEquals(256f, back.patternPeriod);
            assertEquals(s.distortion, back.distortion);
            assertArrayEquals(s.extinction, back.extinction);
        }
    }

    /** Light from the scene dies exponentially per channel; the water's own light builds up as gradually. */
    @Test
    void theFogWorksInGradually() {
        UnderwaterSettings s = CendaRender.underwaterDefaults();
        float previousAdded = 0f;
        float previousKept = 1f;
        for (float distance = 1f; distance <= 64f; distance *= 2f) {
            float[] fog = CendaRender.underwaterFog(s, 4f, 0f, distance);
            for (int c = 0; c < 3; c++) {
                assertEquals(Math.exp(-s.extinction[c] * distance), fog[c], 1e-5, "transmittance " + c);
            }
            assertTrue(fog[0] < fog[1] && fog[1] < fog[2], "red dies first at " + distance);
            assertTrue(fog[5] > previousAdded && fog[2] < previousKept, "monotonic at " + distance);
            assertTrue(fog[5] <= 1f + 1e-4f, "never more than the scatter colour");
            previousAdded = fog[5];
            previousKept = fog[2];
        }
        // One block of water barely shows.
        float[] near = CendaRender.underwaterFog(s, 4f, 0f, 1f);
        assertTrue(near[2] > 0.95f && near[5] < 0.03f);
    }

    @Test
    void theWaterIsBrighterLookingUpAndDarkerDeepDown() {
        UnderwaterSettings s = CendaRender.underwaterDefaults();
        float up = CendaRender.underwaterFog(s, 12f, 0.5f, 200f)[5];
        float level = CendaRender.underwaterFog(s, 12f, 0f, 200f)[5];
        float down = CendaRender.underwaterFog(s, 12f, -0.5f, 200f)[5];
        // The upward ray stops at the surface, 24 blocks on: per block of water it is the brightest.
        assertTrue(up / 24f > level / 200f);
        assertTrue(level > down, "level " + level + " vs down " + down);
        float deep = CendaRender.underwaterFog(s, 60f, 0f, 200f)[5];
        assertTrue(deep < level * 0.5f, "five times deeper is much darker: " + deep + " vs " + level);
        assertTrue(deep >= s.minLight * 0.99f, "but never below the floor: " + deep);
    }

    @Test
    void settingsOutOfRangeAreRefused() {
        UnderwaterSettings s = CendaRender.underwaterDefaults();
        s.minLight = 1.5f;
        assertThrows(IllegalStateException.class, () -> CendaRender.underwaterFog(s, 1f, 0f, 1f));
        s.minLight = 0.1f;
        s.extinction[0] = -0.1f;
        assertThrows(IllegalStateException.class, () -> CendaRender.underwaterFog(s, 1f, 0f, 1f));
    }
}
