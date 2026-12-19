// FROZEN PARITY MODEL - NEVER EDIT. The cascade scheduling of Stonebreak's ShadowMapRenderer
// (stonebreak-game rendering/gameWorld/shadow/ShadowMapRenderer.java, renderShadowPass + computeUpdateMask +
// refreshQualitySettings + suspend) as it was before OpenMason #131 moved it into the native library
// (mason/lights.h, mlt_sun_*). Only the scheduling state machine is kept, with the same JOML Vector3f / Vector3d
// operations in the same order; the GL work, the cascade fit and the Settings / Player lookups are replaced by
// the values they produced (passed in), so SunScheduleParityTest compares the port against what the game ran.
package com.openmason.engine.rendering.lighting;

import org.joml.Vector3d;
import org.joml.Vector3dc;
import org.joml.Vector3f;
import org.joml.Vector3fc;

import java.util.Arrays;

final class FrozenSunSchedule {

    /** Below this sun elevation (y of the sun direction) shadows are fully faded out. */
    static final float SUN_FADE_START = 0.02f;
    /** Elevation span over which shadows fade in above {@link #SUN_FADE_START}. */
    static final float SUN_FADE_RANGE = 0.10f;
    /** Light-direction dot below which the shadow light has jumped (sun → moon), not crept. */
    static final float KEY_JUMP_DOT = 0.99f;
    static final int[] CASCADE_UPDATE_INTERVAL = {1, 2, 4};
    static final int[] CASCADE_UPDATE_PHASE = {0, 1, 2};
    /** Camera translation (as a fraction of cascade radius) that forces an early refresh. */
    static final float STALE_MOVE_FRACTION = 0.05f;
    /** Camera forward-vector dot below which a stale cascade refreshes early (~2.5°). */
    static final float STALE_TURN_DOT = 0.999f;
    /** ShadowSettings.CASCADE_COUNT. */
    static final int CASCADE_COUNT = 3;

    private final boolean[] updateMask = new boolean[CASCADE_COUNT];
    private final Vector3d[] lastUpdatePos = new Vector3d[CASCADE_COUNT];
    private final Vector3f[] lastUpdateFwd = new Vector3f[CASCADE_COUNT];
    private final Vector3f cameraForward = new Vector3f();
    private final Vector3f sunDir = new Vector3f();
    /** cascades[i].radius: the last fit, as the host reports it. */
    private final float[] cascadeRadius = new float[CASCADE_COUNT];

    private boolean active;
    private boolean needsFullRefresh = true;
    private long frameIndex;
    /** effectiveStrength / settings.strength(). */
    private float elevationFade;
    /** Stands in for appliedQuality + appliedDistance: any change of the user's value is a settings change. */
    private int appliedQuality;
    /** needsFullRefresh as computeUpdateMask found it this frame. */
    private boolean full;

    FrozenSunSchedule(int quality) {
        this.appliedQuality = quality;
        for (int i = 0; i < CASCADE_COUNT; i++) {
            lastUpdatePos[i] = new Vector3d();
            lastUpdateFwd[i] = new Vector3f(0, 0, -1);
        }
    }

    private void refreshQualitySettings(int quality) {
        if (quality == appliedQuality) {
            return;
        }
        appliedQuality = quality;
        needsFullRefresh = true;
    }

    /**
     * renderShadowPass with a world and a player.
     *
     * @param shadowsEnabled the user's shadows toggle
     * @param quality        the user's quality + distance (compared with the applied one)
     * @param sunDirection   the key light
     * @param position       player.getPosition()
     * @param forward        player.getViewMatrix().positiveZ(..).negate()
     * @param radii          cascades[i].radius before this frame's fit
     */
    void renderShadowPass(boolean shadowsEnabled, int quality, Vector3f sunDirection, Vector3dc position,
                          Vector3fc forward, float[] radii) {
        active = false;
        full = false;
        Arrays.fill(updateMask, false);
        if (!shadowsEnabled) {
            needsFullRefresh = true; // Map contents go stale while the pass is off.
            return;
        }
        float fade = Math.clamp((sunDirection.y - SUN_FADE_START) / SUN_FADE_RANGE, 0.0f, 1.0f);
        if (fade <= 0.0f) {
            needsFullRefresh = true;
            return; // Sun (or moon) below the horizon — no shadows.
        }
        refreshQualitySettings(quality);
        elevationFade = fade;
        if (sunDir.dot(sunDirection.x, sunDirection.y, sunDirection.z) < KEY_JUMP_DOT * sunDirection.length()) {
            needsFullRefresh = true;
        }
        sunDir.set(sunDirection).normalize();

        System.arraycopy(radii, 0, cascadeRadius, 0, CASCADE_COUNT);
        computeUpdateMask(position, forward);

        for (int i = 0; i < CASCADE_COUNT; i++) {
            if (!updateMask[i]) {
                continue;
            }
            lastUpdatePos[i].set(position);
            lastUpdateFwd[i].set(cameraForward);
        }
        frameIndex++;
        active = true;
    }

    void suspend() {
        active = false;
        needsFullRefresh = true;
    }

    private void computeUpdateMask(Vector3dc pos, Vector3fc forward) {
        cameraForward.set(forward);
        full = needsFullRefresh;
        for (int i = 0; i < CASCADE_COUNT; i++) {
            if (needsFullRefresh || frameIndex % CASCADE_UPDATE_INTERVAL[i] == CASCADE_UPDATE_PHASE[i]) {
                updateMask[i] = true;
                continue;
            }
            float moved = (float) lastUpdatePos[i].distance(pos);
            float turned = lastUpdateFwd[i].dot(cameraForward);
            updateMask[i] = moved > Math.max(1.0f, cascadeRadius[i] * STALE_MOVE_FRACTION)
                || turned < STALE_TURN_DOT;
        }
        needsFullRefresh = false;
    }

    boolean active() {
        return active;
    }

    /** The shadow-strength multiplier of an active frame; 0 when the pass drew nothing. */
    float fade() {
        return active ? elevationFade : 0f;
    }

    boolean update(int cascade) {
        return updateMask[cascade];
    }

    boolean full() {
        return full;
    }
}
