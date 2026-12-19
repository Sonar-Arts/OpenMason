package com.openmason.engine.rendering.postfx.effects;

import com.openmason.engine.rendering.CendaRender;
import com.openmason.engine.rendering.postfx.FullscreenQuad;
import com.openmason.engine.rendering.postfx.PostFxFrameParams;
import com.openmason.engine.rendering.postfx.PostProcessingEffect;

/**
 * Screen-space god rays (crepuscular rays) via radial blur, after GPU Gems 3 ch. 13: a binding over the native
 * pass {@code cx_godrays_*} ({@code cenda/render.h}), which was ported from this class's Java (OpenMason #127,
 * parity: {@code GodRaysNativeParityGlTest} against the frozen copy).
 *
 * <p>A half-resolution mask of the sun's glow where the scene depth is the far plane, scaled by how much of the
 * sky's light reaches the eye ({@link PostFxFrameParams#skyTransmittanceTexture()}: cloud, rain), is blurred
 * radially toward the sun's screen position and added into the HDR scene before the tone map. Rays take the sun's
 * colour; they fade out as the sun nears the screen edge and are skipped with the sun behind the camera or at
 * {@link PostFxFrameParams#effectStrength()} 0.</p>
 */
public class GodRaysEffect implements PostProcessingEffect {

    private CendaRender.GodRays pass;
    private final float[] view = new float[16];
    private final float[] projection = new float[16];
    private final float[] sun = new float[6];

    @Override
    public void init(int width, int height) {
        pass = CendaRender.createGodRays();
    }

    @Override
    public void resize(int width, int height) {
        // The native pass sizes its mask from each frame's output size.
    }

    @Override
    public void apply(int sceneColorTexture, int sceneDepthTexture, int outputWidth, int outputHeight,
                      FullscreenQuad quad, PostFxFrameParams params) {
        if (sceneDepthTexture == 0 || params.effectStrength() <= 0.001f) return;
        params.viewMatrix().get(view);
        params.projectionMatrix().get(projection);
        sun[0] = params.sunDirection().x;
        sun[1] = params.sunDirection().y;
        sun[2] = params.sunDirection().z;
        sun[3] = params.sunColor().x;
        sun[4] = params.sunColor().y;
        sun[5] = params.sunColor().z;
        pass.apply(sceneDepthTexture, params.skyTransmittanceTexture(), outputWidth, outputHeight, view, projection,
            sun, params.effectStrength());
    }

    @Override
    public void cleanup() {
        if (pass != null) {
            pass.close();
            pass = null;
        }
    }
}
