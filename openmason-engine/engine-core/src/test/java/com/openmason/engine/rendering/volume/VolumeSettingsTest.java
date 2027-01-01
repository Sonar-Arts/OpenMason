package com.openmason.engine.rendering.volume;

import com.openmason.engine.rendering.CendaRender;
import org.junit.jupiter.api.Test;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.util.List;

import static org.junit.jupiter.api.Assertions.assertArrayEquals;
import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertThrows;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;

/**
 * The volumetrics pass's GL-free half on the Java side: the settings and frame mirror their native structs field
 * for field (the native side asserts the sizes), the defaults come from the native library, and the sources are
 * complete text.
 */
class VolumeSettingsTest {

    @Test
    void theDefaultsComeFromTheNativeLibrary() {
        assumeTrue(CendaRender.isAvailable(), () -> "Cenda render unavailable: " + CendaRender.unavailableReason());
        VolumeSettings s = CendaRender.volumeDefaults();
        assertEquals(2, s.cascadeCount);
        assertArrayEquals(new int[] {256, 256}, s.lightTexels);
        assertArrayEquals(new int[] {32, 32}, s.lightLayers);
        assertArrayEquals(new float[] {8f, 48f}, s.lightTexel);
        assertEquals(2, s.divisor);
        assertEquals(1, s.interleave);
        assertEquals(256, s.maxSteps);
        assertEquals(0.9f, s.historyWeight);
        assertEquals(1f, s.compositeDither);
    }

    @Test
    void settingsSurviveARoundTripThroughTheStruct() {
        VolumeSettings s = new VolumeSettings();
        // A different value in every field, so a swapped offset shows.
        s.cascadeCount = 1;
        s.lightTexels[0] = 101;
        s.lightTexels[1] = 102;
        s.lightLayers[0] = 11;
        s.lightLayers[1] = 12;
        s.lightTexel[0] = 3.5f;
        s.lightTexel[1] = 4.5f;
        s.lightReach = 5f;
        s.skyReach = 6f;
        s.minLightSlope = 7f;
        s.bakeBudget = 8;
        s.maxBakeSteps = 9;
        s.divisor = 10;
        s.interleave = 30;
        s.maxSteps = 13;
        s.minStep = 14f;
        s.maxStep = 15f;
        s.stepGrowth = 16f;
        s.emptyStride = 17f;
        s.maxStepDepth = 18f;
        s.minTransmittance = 19f;
        s.lowStride = 20f;
        s.localLightStep = 21f;
        s.cheapLightBelow = 22f;
        s.localSkyStep = 29f;
        s.localQuality = 2;
        s.lodFootprint = 23f;
        s.lodDither = 24f;
        s.historyWeight = 25f;
        s.farDistance = 26f;
        s.depthTolerance = 27f;
        s.compositeDither = 28f;
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment struct = arena.allocate(VolumeSettings.BYTES, 4);
            s.writeTo(struct);
            VolumeSettings r = VolumeSettings.readFrom(struct);
            assertEquals(1, r.cascadeCount);
            assertArrayEquals(s.lightTexels, r.lightTexels);
            assertArrayEquals(s.lightLayers, r.lightLayers);
            assertArrayEquals(s.lightTexel, r.lightTexel);
            float[] expect = {5f, 6f, 7f, 14f, 15f, 16f, 17f, 18f, 19f, 20f, 21f, 22f, 29f, 23f, 24f, 25f, 26f, 27f, 28f};
            float[] got = {r.lightReach, r.skyReach, r.minLightSlope, r.minStep, r.maxStep, r.stepGrowth,
                r.emptyStride, r.maxStepDepth, r.minTransmittance, r.lowStride, r.localLightStep, r.cheapLightBelow,
                r.localSkyStep,
                r.lodFootprint, r.lodDither, r.historyWeight, r.farDistance, r.depthTolerance, r.compositeDither};
            assertArrayEquals(expect, got);
            assertArrayEquals(new int[] {8, 9, 10, 30, 13, 2},
                new int[] {r.bakeBudget, r.maxBakeSteps, r.divisor, r.interleave, r.maxSteps, r.localQuality});
        }
    }

    @Test
    void theFrameFillsItsStructExactly() {
        VolumeFrame f = new VolumeFrame();
        f.originX = 1L << 40;
        f.lightDirection[1].set(0f, -1f, 0f);
        f.units3d[1] = 44;
        f.dissolveEnd = 1152f;
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment struct = arena.allocate(VolumeFrame.BYTES, 8);
            f.writeTo(struct);   // throws when the layout drifted
            assertEquals(1L << 40, struct.get(java.lang.foreign.ValueLayout.JAVA_LONG, 0));
            assertEquals(44, struct.get(java.lang.foreign.ValueLayout.JAVA_INT, VolumeFrame.BYTES - 16));
            assertEquals(1152f, struct.get(java.lang.foreign.ValueLayout.JAVA_FLOAT, VolumeFrame.BYTES - 4));
            assertEquals(-1f, struct.get(java.lang.foreign.ValueLayout.JAVA_FLOAT, 192 + 12 + 4));
        }
    }

    @Test
    void theSampleSourcesAreCompleteText() {
        VolumeSources sample = VolumeSources.sample();
        assertTrue(sample.module().contains("VolSite volSite(vec3 p)"));
        assertTrue(sample.module().contains("float volEntry(float y, float dirY)"), "the module includes its entry");
        assertTrue(sample.entryModule().contains("float volEntry(float y, float dirY)"));
        assertTrue(!sample.module().contains("#include"), "includes are resolved before the text goes native");
        // Every stage carries the marker the native side splices at, and no include is left in it.
        assertTrue(VolumeSources.stage(VolumeSources.MARCH).contains("// @volume-module"));
        assertTrue(VolumeSources.stage(VolumeSources.LIGHT_BAKE).contains("// @volume-module"));
        assertTrue(VolumeSources.stage(VolumeSources.TEMPORAL).contains("// @volume-entry"));
        assertTrue(VolumeSources.stage(VolumeSources.COMPOSITE).contains("// @volume-entry"));
        for (String stage : List.of(VolumeSources.MARCH, VolumeSources.LIGHT_BAKE, VolumeSources.TEMPORAL,
            VolumeSources.COMPOSITE)) {
            assertTrue(!VolumeSources.stage(stage).contains("#include"), stage);
        }
        assertThrows(IllegalArgumentException.class, () -> new VolumeSources("m", "e", List.of(), ""));
        assertThrows(IllegalArgumentException.class,
            () -> new VolumeSources("m", "e", List.of("", "", "", "", ""), ""));
    }
}
