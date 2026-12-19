package com.openmason.engine.rendering.postfx;

import org.joml.Matrix4d;
import org.joml.Matrix4f;

import java.util.ArrayList;
import java.util.List;
import java.util.logging.Level;
import java.util.logging.Logger;

import static org.lwjgl.opengl.GL11.*;
import static org.lwjgl.opengl.GL13.GL_TEXTURE0;
import static org.lwjgl.opengl.GL13.glActiveTexture;
import static org.lwjgl.opengl.GL20.glUseProgram;
import static org.lwjgl.opengl.GL30.*;

/**
 * Coordinates the HDR scene target, screen-space effects and the final tone-mapping pass.
 *
 * <p>Usage per frame: {@link #beginFrame()} → render the 3D scene normally →
 * {@link #endFrame(PostFxFrameParams)}. The scene renders into a {@code GL_R11F_G11F_B10F}
 * target: the scene shaders' own (display-referred, gamma 2.2) colour, unclamped, so light
 * brighter than white survives. {@code endFrame} lets each registered
 * {@link PostProcessingEffect} composite into that HDR scene (god rays add to it), blits the
 * scene's depth to the default framebuffer, and finally draws the scene there through the native
 * post stack ({@link com.openmason.engine.rendering.CendaRender.Post}, #127): bloom, exposure, the
 * night grade, the tone curve (fitted ACES unless the settings pick AgX), colour grading and FXAA.
 * Every effect is off until {@link #setSettings} turns it on; then the final pass is exactly the
 * old tone map.</p>
 *
 * <p>Screen-space ambient occlusion needs the host's help: opaque shaders write their ambient
 * light to location 1 ({@code /shaders/postfx/ambient_out.glsl}) between
 * {@link #beginAmbientCapture()} and {@link #endAmbientCapture()}, and the host calls
 * {@link #applyAmbientOcclusion(Matrix4f)} once the opaque scene is drawn, before anything reads
 * the scene colour back (water, translucents).</p>
 *
 * <p>TAA ({@link PostFxSettings#AA_TAA}) needs the host to jitter its projection: before the scene draws,
 * {@link #taaJitter(float[])} gives this frame's sub-pixel offset (apply it as
 * {@code translate(x, y, 0) x projection} to every scene draw), and before {@code endFrame}
 * {@link #setTemporalCamera} gives the unjittered camera; {@link #resetHistory()} after a cut.</p>
 *
 * <p>After {@code endFrame} returns, GL state matches what overlay/UI code expects following a
 * world render: default framebuffer bound, window viewport, depth test on (GL_LESS), depth
 * writes on, blending off, no program/VAO/texture bound. UI drawn after it is not tone mapped.</p>
 */
public class PostProcessingPipeline {

    private static final Logger LOGGER = Logger.getLogger(PostProcessingPipeline.class.getName());

    private final RenderTarget sceneTarget;
    private final FullscreenQuad quad;
    private final com.openmason.engine.rendering.CendaRender.Post post;
    private PostFxSettings settings;
    private int frameIndex;
    private final List<PostProcessingEffect> effects = new ArrayList<>();

    // TAA: this frame's and the last frame's unjittered view-projection and render-space origin.
    private final Matrix4d currentViewProjection = new Matrix4d();
    private final Matrix4d previousViewProjection = new Matrix4d();
    private final float[] reprojection = new float[16];
    private final float[] unjitteredProjection = new float[16];
    private double originX, originY, originZ, previousOriginX, previousOriginY, previousOriginZ;
    private boolean cameraSet;
    private boolean havePrevious;
    private boolean resetHistory = true;
    private final float[] jitter = new float[2];
    /** An origin that moves farther than this between frames is a cut: the history is dropped. */
    private static final double CUT_DISTANCE = 128.0;

    /**
     * Whether the depth blit to the default framebuffer is supported. Depth blits fail with
     * GL_INVALID_OPERATION when the default framebuffer's depth format differs from the scene
     * target's; in that case depth is not copied from then on.
     */
    private boolean depthBlitSupported = true;
    private boolean depthBlitProbed = false;

    public PostProcessingPipeline(int width, int height) {
        sceneTarget = new RenderTarget(width, height, true, GL_R11F_G11F_B10F);
        quad = new FullscreenQuad();
        post = com.openmason.engine.rendering.CendaRender.createPost();
        settings = post.settings();
        post.ambientAttach(sceneTarget.getFboId(), sceneTarget.getWidth(), sceneTarget.getHeight());
    }

    /** Replaces the post stack's settings (clamped natively); see {@link PostFxSettings}. */
    public void setSettings(PostFxSettings next) {
        post.settings(next);
        settings = post.settings();
    }

    /** A copy of the post stack's current (clamped) settings. */
    public PostFxSettings settings() {
        return settings.copy();
    }

    /**
     * The colour-grading LUT ({@code size}^3 RGBA8 texels, red fastest, then green, then blue),
     * applied when grading is on; {@code null} removes it.
     */
    public void setColorLut(byte[] rgba, int size) {
        post.lut(rgba, size);
    }

    /** Whether screen-space ambient occlusion is on (the host's capture is worth drawing). */
    public boolean isAmbientOcclusionActive() {
        return settings.ao;
    }

    /** Turns the ambient capture on: opaque draws from here write location 1. */
    public void beginAmbientCapture() {
        post.ambientCapture(sceneTarget.getFboId(), true);
    }

    /** Turns the ambient capture off. */
    public void endAmbientCapture() {
        post.ambientCapture(sceneTarget.getFboId(), false);
    }

    /**
     * Takes the occluded share of the captured ambient light out of the scene. Call once the
     * opaque scene is drawn, with the scene's projection; restores every GL state it touches.
     * A no-op while ambient occlusion is off.
     */
    public void applyAmbientOcclusion(Matrix4f projection) {
        if (!settings.ao) return;
        float[] m = new float[16];
        projection.get(m);
        post.ambientOcclusion(sceneTarget.getColorTexture(), sceneTarget.getDepthTexture(),
                sceneTarget.getWidth(), sceneTarget.getHeight(), m, frameIndex);
    }

    /** Whether TAA is on (the host should jitter its projection by {@link #taaJitter}). */
    public boolean isTemporalActive() {
        return settings.aa == PostFxSettings.AA_TAA;
    }

    /**
     * This frame's TAA jitter in NDC into {@code out} (x, y); (0, 0) while TAA is off. The host draws the scene with
     * {@code translate(x, y, 0) x projection}.
     */
    public float[] taaJitter(float[] out) {
        post.jitter(sceneTarget.getWidth(), sceneTarget.getHeight(), jitter);
        out[0] = jitter[0];
        out[1] = jitter[1];
        return out;
    }

    /**
     * The frame's unjittered camera for TAA's reprojection: {@code projection} and {@code view} as the scene used
     * them (without the jitter) and the world position of render space's origin (a host that rebases its render
     * space each frame, as a large world does; 0 otherwise). Call each frame before {@link #endFrame}.
     */
    public void setTemporalCamera(Matrix4f projection, Matrix4f view, double originX, double originY, double originZ) {
        currentViewProjection.set(projection).mul(new Matrix4d().set(view));
        projection.get(unjitteredProjection);
        this.originX = originX;
        this.originY = originY;
        this.originZ = originZ;
        cameraSet = true;
    }

    /** Drops TAA's history (a cut, a teleport, a new world): the next frame starts fresh. */
    public void resetHistory() {
        resetHistory = true;
    }

    /** The reprojection for this frame; false when there is no usable previous frame. */
    private boolean computeReprojection() {
        if (!cameraSet || !havePrevious) return false;
        double dx = originX - previousOriginX, dy = originY - previousOriginY, dz = originZ - previousOriginZ;
        Matrix4d r = new Matrix4d(previousViewProjection).translate(dx, dy, dz);
        Matrix4d inverse = new Matrix4d(currentViewProjection);
        if (Math.abs(inverse.determinant()) < 1e-30) return false;
        r.mul(inverse.invert());
        r.get(reprojection);
        return true;
    }

    /** A post-stack texture for debug views ({@code CendaRender.Post.TEXTURE_*}), 0 if none. */
    public int debugTexture(int which) {
        return post.texture(which);
    }

    /**
     * Registers an effect, initializing its GPU resources at the current output size.
     */
    public void addEffect(PostProcessingEffect effect) {
        effect.init(sceneTarget.getWidth(), sceneTarget.getHeight());
        effects.add(effect);
    }

    /**
     * Binds the scene framebuffer and clears it. Call before rendering the 3D scene.
     */
    public void beginFrame() {
        sceneTarget.bind();
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        post.beginFrame(sceneTarget.getFboId());
        frameIndex++;
    }

    /**
     * Composites the effects into the HDR scene, copies its depth to the default framebuffer,
     * tone maps it there, and restores the GL state contract expected by overlay/UI rendering.
     */
    public void endFrame(PostFxFrameParams params) {
        int width = sceneTarget.getWidth();
        int height = sceneTarget.getHeight();

        // Effects add into the HDR scene, so they pass through the tone map with it.
        sceneTarget.bind();
        for (PostProcessingEffect effect : effects) {
            effect.apply(sceneTarget.getColorTexture(), sceneTarget.getDepthTexture(),
                    width, height, quad, params);
        }

        blitDepthToDefaultFramebuffer(width, height);

        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glViewport(0, 0, width, height);
        if (settings.aa == PostFxSettings.AA_TAA) {
            boolean reprojected = computeReprojection();
            post.finish(sceneTarget.getColorTexture(), width, height, params.exposure(), params.nightAdaptation(),
                    sceneTarget.getDepthTexture(), reprojected ? reprojection : null,
                    cameraSet ? unjitteredProjection : null, resetHistory || !reprojected || cutSinceLastFrame());
            resetHistory = false;
        } else {
            post.finish(sceneTarget.getColorTexture(), width, height, params.exposure(), params.nightAdaptation());
            resetHistory = true;
        }
        if (cameraSet) {
            previousViewProjection.set(currentViewProjection);
            previousOriginX = originX;
            previousOriginY = originY;
            previousOriginZ = originZ;
            havePrevious = true;
            cameraSet = false;
        } else {
            havePrevious = false;
        }

        // State contract: leave GL exactly as overlay/UI code expects after a world render.
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glViewport(0, 0, width, height);
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(GL_LESS);
        glDepthMask(true);
        glDisable(GL_BLEND);
        glUseProgram(0);
        glBindVertexArray(0);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, 0);
    }

    /** Whether render space's origin jumped between the frames (a teleport): reprojecting that far is pointless. */
    private boolean cutSinceLastFrame() {
        double dx = originX - previousOriginX, dy = originY - previousOriginY, dz = originZ - previousOriginZ;
        return dx * dx + dy * dy + dz * dz > CUT_DISTANCE * CUT_DISTANCE;
    }

    /**
     * Copies the scene's depth to the default framebuffer, for overlays that depth-test
     * against the world (the pause menu's depth curtain).
     */
    private void blitDepthToDefaultFramebuffer(int width, int height) {
        if (!depthBlitSupported) {
            return;
        }
        glBindFramebuffer(GL_READ_FRAMEBUFFER, sceneTarget.getFboId());
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);

        if (!depthBlitProbed) {
            // Drain any pre-existing error so the probe below is unambiguous.
            while (glGetError() != GL_NO_ERROR) {
                // discard
            }
        }

        glBlitFramebuffer(0, 0, width, height, 0, 0, width, height, GL_DEPTH_BUFFER_BIT, GL_NEAREST);

        if (!depthBlitProbed) {
            depthBlitProbed = true;
            if (glGetError() != GL_NO_ERROR) {
                // Depth format mismatch with the default framebuffer: skip depth from now on.
                // Downstream depth-dependent draws (pause-menu depth curtain) then see the
                // pre-frame default depth buffer.
                depthBlitSupported = false;
                LOGGER.log(Level.WARNING,
                        "Depth blit to the default framebuffer rejected by driver; overlays will not see scene depth");
            }
        }
    }

    /**
     * Resizes the scene target and all effects. Safe to call with zero dimensions
     * (minimized window) — the call is ignored.
     */
    public void resize(int width, int height) {
        if (width <= 0 || height <= 0) {
            return;
        }
        sceneTarget.resize(width, height);
        resetHistory = true;
        post.ambientAttach(sceneTarget.getFboId(), sceneTarget.getWidth(), sceneTarget.getHeight());
        for (PostProcessingEffect effect : effects) {
            effect.resize(width, height);
        }
    }

    public void cleanup() {
        for (PostProcessingEffect effect : effects) {
            effect.cleanup();
        }
        effects.clear();
        post.close();
        quad.cleanup();
        sceneTarget.cleanup();
    }
}
