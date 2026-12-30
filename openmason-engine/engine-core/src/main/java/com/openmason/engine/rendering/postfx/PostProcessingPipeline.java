package com.openmason.engine.rendering.postfx;

import com.openmason.engine.cenda.NativeApi;
import com.openmason.engine.rendering.CendaRender;
import org.joml.Matrix4f;
import org.joml.Vector3f;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;

/**
 * The HDR target a scene is drawn into and the effects between it and the screen: the FFM binding of the post chain
 * ({@code mpo_*}, {@code mason/post.h}).
 *
 * <p>Usage per frame: {@link #beginFrame()} → render the 3D scene normally → {@link #endFrame(PostFxFrameParams)}. The scene
 * is the shaders' own (display-referred, gamma 2.2) colour, unclamped, so light brighter than white survives until the tone
 * curve. {@code endFrame} adds god rays, copies the scene's depth to the default framebuffer and draws the scene there
 * through the post stack ({@link CendaRender.Post}): every effect of that is off until {@link #setSettings} turns it on.</p>
 *
 * <p>Screen-space ambient occlusion needs the host's help: opaque shaders write their ambient light to location 1
 * ({@code /shaders/postfx/ambient_out.glsl}) between {@link #beginAmbientCapture()} and {@link #endAmbientCapture()}, and the
 * host calls {@link #applyAmbientOcclusion(Matrix4f)} once the opaque scene is drawn, before anything reads the scene colour
 * back (water, translucents).</p>
 *
 * <p>TAA ({@link PostFxSettings#AA_TAA}) needs the host to jitter its projection: before the scene draws,
 * {@link #taaJitter(float[])} gives this frame's sub-pixel offset (apply it as {@code translate(x, y, 0) x projection} to
 * every scene draw), and before {@code endFrame} {@link #setTemporalCamera} gives the unjittered camera;
 * {@link #resetHistory()} after a cut.</p>
 *
 * <p>After {@code endFrame} returns, GL state matches what overlay/UI code expects following a world render: default
 * framebuffer bound, window viewport, depth test on (GL_LESS), depth writes on, blending off, no program/VAO/texture bound.
 * UI drawn after it is not tone mapped.</p>
 */
public class PostProcessingPipeline {

    private static final Logger LOGGER = LoggerFactory.getLogger(PostProcessingPipeline.class);

    private static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT;
    private static final ValueLayout.OfFloat F32 = ValueLayout.JAVA_FLOAT;
    private static final ValueLayout.OfDouble F64 = ValueLayout.JAVA_DOUBLE;

    /** {@code mpo_frame}: the TAA camera (projection, view, origin), then view, projection and what is left. */
    private static final long FRAME_BYTES = 328, CAMERA_VIEW = 64, ORIGIN = 128, VIEW = 152, PROJECTION = 216, REST = 280,
        TRANSMITTANCE = 308, HAS_CAMERA = 320;

    private final Arena arena = Arena.ofShared();
    private final MemorySegment frame = arena.allocate(FRAME_BYTES, 8);
    private final MemorySegment matrix = arena.allocate(64, 16);
    private MemorySegment chain;
    private final CendaRender.Post post;
    private PostFxSettings settings;

    public PostProcessingPipeline(int width, int height) {
        MasonPost.API.require();
        CendaRender.requireGl();
        try (Arena call = Arena.ofConfined()) {
            MemorySegment sources = CendaRender.shaders(call, CendaRender.POST_SHADERS,
                "/shaders/postfx/godrays_occlusion.frag", "/shaders/postfx/godrays_blur.frag");
            chain = MasonPost.made((MemorySegment) MasonPost.CREATE.invokeExact(width, height, sources));
            post = CendaRender.Post.of((MemorySegment) MasonPost.STACK.invokeExact(chain));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
        settings = post.settings();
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
        ambientCapture(1);
    }

    /** Turns the ambient capture off. */
    public void endAmbientCapture() {
        ambientCapture(0);
    }

    private void ambientCapture(int on) {
        try {
            MasonPost.checked((int) MasonPost.AMBIENT_CAPTURE.invokeExact(chain, on));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /**
     * Takes the occluded share of the captured ambient light out of the scene. Call once the
     * opaque scene is drawn, with the scene's projection; restores every GL state it touches.
     * A no-op while ambient occlusion is off.
     */
    public void applyAmbientOcclusion(Matrix4f projection) {
        projection.getToAddress(matrix.address());
        try {
            MasonPost.checked((int) MasonPost.AMBIENT_OCCLUSION.invokeExact(chain, matrix));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /**
     * This frame's TAA jitter in NDC into {@code out} (x, y); (0, 0) while TAA is off. The host draws the scene with
     * {@code translate(x, y, 0) x projection}.
     */
    public float[] taaJitter(float[] out) {
        try {
            MasonPost.checked((int) MasonPost.JITTER.invokeExact(chain, matrix));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
        out[0] = matrix.get(F32, 0);
        out[1] = matrix.get(F32, 4);
        return out;
    }

    /**
     * The frame's unjittered camera for TAA's reprojection: {@code projection} and {@code view} as the scene used
     * them (without the jitter) and the world position of render space's origin (a host that rebases its render
     * space each frame, as a large world does; 0 otherwise). Call each frame before {@link #endFrame}.
     */
    public void setTemporalCamera(Matrix4f projection, Matrix4f view, double originX, double originY, double originZ) {
        projection.getToAddress(frame.address());
        view.getToAddress(frame.address() + CAMERA_VIEW);
        frame.set(F64, ORIGIN, originX);
        frame.set(F64, ORIGIN + 8, originY);
        frame.set(F64, ORIGIN + 16, originZ);
        frame.set(I32, HAS_CAMERA, 1);
    }

    /** Drops TAA's history (a cut, a teleport, a new world): the next frame starts fresh. */
    public void resetHistory() {
        try {
            MasonPost.RESET_HISTORY.invokeExact(chain);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** A post-stack texture for debug views ({@code CendaRender.Post.TEXTURE_*}), 0 if none. */
    public int debugTexture(int which) {
        return post.texture(which);
    }

    /** Binds the scene framebuffer and clears it. Call before rendering the 3D scene. */
    public void beginFrame() {
        try {
            MasonPost.checked((int) MasonPost.BEGIN_FRAME.invokeExact(chain));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /**
     * Composites the effects into the HDR scene, copies its depth to the default framebuffer,
     * tone maps it there, and restores the GL state contract expected by overlay/UI rendering.
     */
    public void endFrame(PostFxFrameParams params) {
        params.viewMatrix().getToAddress(frame.address() + VIEW);
        params.projectionMatrix().getToAddress(frame.address() + PROJECTION);
        Vector3f sun = params.sunDirection(), color = params.sunColor();
        float[] rest = {sun.x, sun.y, sun.z, color.x, color.y, color.z, params.effectStrength(), 0f, params.exposure(),
            params.nightAdaptation()};
        MemorySegment.copy(rest, 0, frame, F32, REST, rest.length);
        frame.set(I32, TRANSMITTANCE, params.skyTransmittanceTexture());
        try {
            if (MasonPost.checked((int) MasonPost.END_FRAME.invokeExact(chain, frame)) == 1) {
                LOGGER.warn("Depth blit to the default framebuffer rejected by driver; overlays will not see scene depth");
            }
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        } finally {
            frame.set(I32, HAS_CAMERA, 0);
        }
    }

    /**
     * Resizes the scene target and all effects. Safe to call with zero dimensions
     * (minimized window) — the call is ignored.
     */
    public void resize(int width, int height) {
        try {
            MasonPost.checked((int) MasonPost.RESIZE.invokeExact(chain, width, height));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    public void cleanup() {
        if (chain == null) return;
        try {
            MasonPost.DESTROY.invokeExact(chain);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
        chain = null;
        arena.close();
    }
}
