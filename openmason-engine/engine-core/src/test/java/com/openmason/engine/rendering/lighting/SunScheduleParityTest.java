package com.openmason.engine.rendering.lighting;

import org.joml.Vector3d;
import org.joml.Vector3f;
import org.junit.jupiter.api.BeforeAll;
import org.junit.jupiter.api.Test;

import java.util.SplittableRandom;

import static org.junit.jupiter.api.Assertions.assertArrayEquals;
import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertFalse;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;

/**
 * The native sun-cascade schedule ({@code mlt_sun_schedule}, OpenMason #131) against Stonebreak's old
 * ShadowMapRenderer scheduling ({@link FrozenSunSchedule}): over long random sequences (the pass toggled, the sun
 * crossing the horizon, sun-to-moon hand-overs, the viewer walking, teleporting and turning, quality changes,
 * suspends) the plan is the old one every frame: active, fade (bit for bit), each cascade's update and the full
 * refresh.
 */
class SunScheduleParityTest {

    @BeforeAll
    static void requireNative() {
        assumeTrue(MasonLights.isAvailable(), () -> "Mason lights unavailable: " + MasonLights.unavailableReason());
    }

    @Test
    void theDefaultsAreTheOldConstants() {
        MasonLights.SunSettings s = MasonLights.SunSettings.defaults();
        assertEquals(FrozenSunSchedule.CASCADE_COUNT, s.cascades());
        for (int i = 0; i < FrozenSunSchedule.CASCADE_COUNT; i++) {
            assertEquals(FrozenSunSchedule.CASCADE_UPDATE_INTERVAL[i], s.interval()[i], "interval " + i);
            assertEquals(FrozenSunSchedule.CASCADE_UPDATE_PHASE[i], s.phase()[i], "phase " + i);
        }
        assertEquals(FrozenSunSchedule.STALE_MOVE_FRACTION, s.staleMoveFraction());
        assertEquals(1.0f, s.staleMoveMin(), "the old Math.max(1.0f, ..)");
        assertEquals(FrozenSunSchedule.STALE_TURN_DOT, s.staleTurnDot());
        assertEquals(FrozenSunSchedule.SUN_FADE_START, s.fadeStart());
        assertEquals(FrozenSunSchedule.SUN_FADE_RANGE, s.fadeRange());
        assertEquals(FrozenSunSchedule.KEY_JUMP_DOT, s.keyJumpDot());
    }

    @Test
    void longRandomSequencesScheduleExactlyAsTheOldRenderer() {
        for (long seed = 1; seed <= 12; seed++) runSequence(seed, 6000);
    }

    /** The random driver: one world's frames. */
    private static void runSequence(long seed, int frames) {
        SplittableRandom random = new SplittableRandom(seed * 0x9E3779B97F4A7C15L);
        FrozenSunSchedule old = new FrozenSunSchedule(0);
        int quality = 0, lastQuality = 0;
        boolean enabled = true;
        double sunAngle = random.nextDouble(0, 2 * Math.PI);
        double sunStep = random.nextDouble(0.0005, 0.02);
        float tilt = (float) random.nextDouble(-0.4, 0.4);
        float keyScale = 1f;
        boolean mirrored = false;
        Vector3d anchor = new Vector3d(random.nextDouble(-1e7, 1e7), random.nextDouble(-50, 300), random.nextDouble(-1e7, 1e7));
        Vector3f forward = new Vector3f((float) random.nextDouble(-1, 1), (float) random.nextDouble(-0.5, 0.5),
            (float) random.nextDouble(-1, 1)).normalize();
        float[] radii = {20f, 70f, 250f};
        int active = 0, full = 0, partial = 0;
        int[] updates = new int[3];
        try (MasonLights.SunSchedule sun = MasonLights.SunSchedule.create(MasonLights.SunSettings.defaults())) {
            for (int frame = 0; frame < frames; frame++) {
                // The pass toggled by the user.
                if (random.nextInt(400) == 0) enabled = !enabled;
                // The day turns; now and then the clock jumps.
                sunAngle += sunStep;
                if (random.nextInt(900) == 0) sunAngle += random.nextDouble(0, 2 * Math.PI);
                if (random.nextInt(1500) == 0) mirrored = !mirrored; // a key light from the other side, above the horizon
                if (random.nextInt(700) == 0) keyScale = (float) random.nextDouble(0.3, 3.0); // any length > 0
                float sx = (float) Math.cos(sunAngle), sy = (float) Math.sin(sunAngle);
                Vector3f key = new Vector3f(sx, sy, tilt);
                if (sy < -0.05f) key.set(-sx, -sy, -tilt); // night: the moon is the key light
                if (mirrored) key.set(-key.x, key.y, -key.z);
                key.mul(keyScale);
                // The viewer walks, turns, teleports.
                switch (random.nextInt(10)) {
                    case 0, 1, 2 -> anchor.add(random.nextDouble(-0.4, 0.4), random.nextDouble(-0.1, 0.1),
                        random.nextDouble(-0.4, 0.4));
                    case 3 -> anchor.add(random.nextDouble(-3, 3), 0, random.nextDouble(-3, 3));
                    case 4 -> {
                        if (random.nextInt(40) == 0) {
                            anchor.set(random.nextDouble(-1e8, 1e8), random.nextDouble(-60, 400), random.nextDouble(-1e8, 1e8));
                        }
                    }
                    default -> {
                        // standing still
                    }
                }
                switch (random.nextInt(8)) {
                    case 0, 1 -> forward.add((float) random.nextDouble(-0.02, 0.02), (float) random.nextDouble(-0.02, 0.02),
                        (float) random.nextDouble(-0.02, 0.02)).normalize();
                    case 2 -> {
                        if (random.nextInt(20) == 0) {
                            forward.set((float) random.nextDouble(-1, 1), (float) random.nextDouble(-1, 1),
                                (float) random.nextDouble(-1, 1)).normalize();
                        }
                    }
                    default -> {
                        // looking the same way
                    }
                }
                // The fit changes the cascades' radii now and then.
                if (random.nextInt(50) == 0) {
                    radii = new float[]{(float) random.nextDouble(5, 40), (float) random.nextDouble(30, 120),
                        (float) random.nextDouble(100, 500)};
                }
                if (random.nextInt(300) == 0) quality++;
                if (random.nextInt(600) == 0) {
                    old.suspend();
                    sun.invalidate();
                }

                boolean settingsChanged = quality != lastQuality;
                lastQuality = quality;
                old.renderShadowPass(enabled, quality, key, anchor, forward, radii);
                MasonLights.SunPlan plan = sun.schedule(enabled, settingsChanged, key.x, key.y, key.z,
                    forward.x, forward.y, forward.z, anchor.x, anchor.y, anchor.z, radii);

                String at = "seed " + seed + " frame " + frame + " key " + key + " anchor " + anchor + " forward " + forward;
                assertEquals(old.active(), plan.active(), at + ": active");
                assertEquals(Float.floatToRawIntBits(old.fade()), Float.floatToRawIntBits(plan.fade()),
                    at + ": fade " + plan.fade() + " vs " + old.fade());
                assertEquals(old.full(), plan.full(), at + ": full");
                boolean[] expected = {old.update(0), old.update(1), old.update(2), false};
                boolean[] actual = {plan.update(0), plan.update(1), plan.update(2), plan.update(3)};
                assertArrayEquals(expected, actual, at + ": updates");

                if (plan.active()) {
                    active++;
                    if (plan.full()) full++;
                    else if (!(actual[0] && actual[1] && actual[2])) partial++;
                    for (int i = 0; i < 3; i++) if (actual[i]) updates[i]++;
                }
            }
        }
        // The sequence must exercise the interesting paths, not just pass.
        assertTrue(active > frames / 5, "seed " + seed + ": active frames " + active);
        assertTrue(full > 3, "seed " + seed + ": full refreshes " + full);
        assertTrue(partial > active / 10, "seed " + seed + ": staggered frames " + partial);
        assertTrue(updates[2] < updates[0], "seed " + seed + ": the far cascade updates less often");
    }

    @Test
    void scriptedFramesFollowTheOldRules() {
        try (MasonLights.SunSchedule sun = MasonLights.SunSchedule.create(MasonLights.SunSettings.defaults())) {
            float[] radii = {20f, 70f, 250f};
            // First frame: full.
            MasonLights.SunPlan p = sun.schedule(true, false, 0.3f, 0.8f, 0.1f, 0, 0, -1, 0, 64, 0, radii);
            assertTrue(p.active() && p.full() && p.update(0) && p.update(1) && p.update(2));
            assertEquals(1f, p.fade());
            // Frame 1: cascade 0 every frame, cascade 1 on phase 1, cascade 2 waits for phase 2.
            p = sun.schedule(true, false, 0.3f, 0.8f, 0.1f, 0, 0, -1, 0, 64, 0, radii);
            assertFalse(p.full());
            assertTrue(p.update(0) && p.update(1));
            assertFalse(p.update(2));
            // Frame 2: cascade 2 on its phase; a 1.5-block move is inside cascade 1's max(1, 70 * 0.05) = 3.5.
            p = sun.schedule(true, false, 0.3f, 0.8f, 0.1f, 0, 0, -1, 1.5, 64, 0, radii);
            assertTrue(p.update(0) && p.update(2));
            assertFalse(p.update(1), "1.5 blocks is inside cascade 1's 3.5-block allowance");
            // Low sun: the fade, still active.
            p = sun.schedule(true, false, 1f, 0.07f, 0f, 0, 0, -1, 1.5, 64, 0, radii);
            assertTrue(p.active());
            assertEquals(Math.clamp((0.07f - 0.02f) / 0.10f, 0f, 1f), p.fade());
            // Below the horizon: inactive, then the next active frame is full.
            p = sun.schedule(true, false, 1f, 0.01f, 0f, 0, 0, -1, 1.5, 64, 0, radii);
            assertFalse(p.active());
            assertEquals(0f, p.fade());
            p = sun.schedule(true, false, 1f, 0.07f, 0f, 0, 0, -1, 1.5, 64, 0, radii);
            assertTrue(p.full());
        }
    }
}
