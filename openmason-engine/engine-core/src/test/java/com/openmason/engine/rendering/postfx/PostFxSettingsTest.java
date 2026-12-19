package com.openmason.engine.rendering.postfx;

import com.openmason.engine.rendering.CendaRender;
import org.junit.jupiter.api.Test;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;

import static org.junit.jupiter.api.Assertions.assertArrayEquals;
import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertFalse;
import static org.junit.jupiter.api.Assertions.assertNotSame;
import static org.junit.jupiter.api.Assumptions.assumeTrue;

/**
 * The post stack's settings (#127): the native defaults turn every effect off (so a host keeps its look until it
 * opts in), and the Java mirror of {@code cx_post_settings} carries every slot through a write and a read.
 */
class PostFxSettingsTest {

    @Test
    void theDefaultsTurnEveryEffectOff() {
        assumeTrue(CendaRender.isAvailable(), () -> "Cenda render unavailable: " + CendaRender.unavailableReason());
        PostFxSettings d = CendaRender.postDefaults();
        assertEquals(PostFxSettings.TONEMAPPER_ACES, d.tonemapper);
        assertFalse(d.grade);
        assertFalse(d.bloom);
        assertFalse(d.ao);
        assertEquals(PostFxSettings.AA_NONE, d.aa);
        assertArrayEquals(new float[] {0f, 0f, 0f}, d.lift);
        assertArrayEquals(new float[] {1f, 1f, 1f}, d.gamma);
        assertArrayEquals(new float[] {1f, 1f, 1f}, d.gain);
        assertEquals(1f, d.saturation);
        assertEquals(1f, d.bloomThreshold);
        assertEquals(1f, d.aoRadius);
        assertEquals(0.75f, d.fxaaSubpixel);
        assertEquals(0.9f, d.taaFeedback);
        assertEquals(0f, d.taaNear);
    }

    @Test
    void everySlotSurvivesAWriteAndARead() {
        PostFxSettings s = new PostFxSettings();
        s.tonemapper = PostFxSettings.TONEMAPPER_AGX;
        s.grade = true;
        for (int i = 0; i < 3; i++) {
            s.lift[i] = 0.01f * (i + 1);
            s.gamma[i] = 1.1f + i;
            s.gain[i] = 0.9f - 0.1f * i;
        }
        s.saturation = 1.2f;
        s.lutStrength = 0.5f;
        s.bloom = true;
        s.bloomQuality = 2;
        s.bloomThreshold = 1.5f;
        s.bloomKnee = 0.4f;
        s.bloomIntensity = 0.08f;
        s.bloomRadius = 0.7f;
        s.bloomClamp = 20f;
        s.ao = true;
        s.aoQuality = 0;
        s.aoRadius = 1.25f;
        s.aoStrength = 0.6f;
        s.aoPower = 2f;
        s.aoBias = 0.15f;
        s.aoFadeStart = 30f;
        s.aoFadeEnd = 60f;
        s.aoTagTolerance = 0.03f;
        s.aa = PostFxSettings.AA_FXAA;
        s.aaQuality = 2;
        s.fxaaSubpixel = 0.5f;
        s.taaFeedback = 0.85f;
        s.taaNear = 0.75f;
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment a = arena.allocate(PostFxSettings.BYTES, 4);
            s.writeTo(a);
            PostFxSettings back = PostFxSettings.readFrom(a);
            MemorySegment b = arena.allocate(PostFxSettings.BYTES, 4);
            back.writeTo(b);
            assertArrayEquals(a.toArray(java.lang.foreign.ValueLayout.JAVA_BYTE),
                b.toArray(java.lang.foreign.ValueLayout.JAVA_BYTE));
            assertEquals(0.08f, back.bloomIntensity);
            assertEquals(PostFxSettings.AA_FXAA, back.aa);
            assertEquals(0.03f, back.aoTagTolerance);
            assertEquals(0.85f, back.taaFeedback);
            assertEquals(0.75f, back.taaNear);
        }
        PostFxSettings copy = s.copy();
        assertNotSame(s.lift, copy.lift);
        assertArrayEquals(s.gamma, copy.gamma);
        assertEquals(s.fxaaSubpixel, copy.fxaaSubpixel);
    }
}
