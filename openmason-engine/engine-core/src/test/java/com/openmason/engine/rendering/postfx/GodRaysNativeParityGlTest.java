package com.openmason.engine.rendering.postfx;

import com.openmason.engine.rendering.CendaRender;
import com.openmason.engine.rendering.postfx.effects.GodRaysEffect;
import org.joml.Matrix4f;
import org.joml.Vector3f;
import org.junit.jupiter.api.AfterEach;
import org.junit.jupiter.api.BeforeEach;
import org.junit.jupiter.api.Test;
import org.lwjgl.BufferUtils;
import org.lwjgl.opengl.GL;

import java.nio.ByteBuffer;
import java.nio.FloatBuffer;

import static org.junit.jupiter.api.Assertions.assertArrayEquals;
import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertNotEquals;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;
import static org.lwjgl.glfw.GLFW.*;
import static org.lwjgl.opengl.GL33.*;

/**
 * The native god rays ({@code cx_godrays_*}) against the Java effect they replaced ({@link FrozenGodRaysEffect},
 * frozen in test scope): the same depth (sky and an occluding ridge), the same transmittance and the same frame
 * parameters give the same HDR scene bit for bit, for the sun in the middle, near the edge (faded), off it
 * (nothing), behind the camera (nothing), with and without a transmittance texture, at an odd size. Needs a
 * display: opt in with {@code -Dopenmason.postfx.gl=true}.
 */
class GodRaysNativeParityGlTest {

    private long window;

    @BeforeEach
    void createContext() {
        assumeTrue(Boolean.getBoolean("openmason.postfx.gl"), "opt in with -Dopenmason.postfx.gl=true");
        assumeTrue(CendaRender.isAvailable(), () -> "Cenda render unavailable: " + CendaRender.unavailableReason());
        assertTrue(glfwInit(), "GLFW display unavailable");
        glfwDefaultWindowHints();
        glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
        glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
        glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);
        window = glfwCreateWindow(16, 16, "God rays parity", 0, 0);
        assertNotEquals(0, window);
        glfwMakeContextCurrent(window);
        GL.createCapabilities();
    }

    @AfterEach
    void destroyContext() {
        if (window == 0) return;
        glfwDestroyWindow(window);
        window = 0;
    }

    @Test
    void theNativePassDrawsWhatTheJavaEffectDrew() {
        for (int[] size : new int[][] {{128, 72}, {97, 61}}) {
            int w = size[0], h = size[1];
            int depth = depthTexture(w, h);
            int transmittance = transmittanceTexture(w / 3 + 1, h / 3 + 1);
            Matrix4f projection = new Matrix4f().perspective((float) Math.toRadians(70), (float) w / h, 0.1f, 1000f);
            // Looking along -Z and a little up; the sun's direction is picked per case.
            Matrix4f view = new Matrix4f().rotateX((float) Math.toRadians(-8)).rotateY((float) Math.toRadians(20))
                .translate(3, -70, 5);
            Vector3f sunColor = new Vector3f(1f, 0.78f, 0.52f);
            Vector3f[] suns = {
                towardScreen(view, 0f, 0.2f), towardScreen(view, 0.3f, 0.35f), towardScreen(view, 1.1f, 0.3f),
                towardScreen(view, 3.0f, 0.2f), new Vector3f(view.positiveZ(new Vector3f())).normalize(),
            };
            boolean[] drawn = {true, true, true, false, false};

            FrozenGodRaysEffect frozen = new FrozenGodRaysEffect();
            GodRaysEffect port = new GodRaysEffect();
            FullscreenQuad quad = new FullscreenQuad();
            frozen.init(w, h);
            port.init(w, h);
            int javaTarget = sceneTarget(w, h);
            int nativeTarget = sceneTarget(w, h);
            try {
                for (int i = 0; i < suns.length; i++) {
                    for (int tex : new int[] {transmittance, 0}) {
                        PostFxFrameParams params = new PostFxFrameParams(view, projection, suns[i], sunColor, 0.7f,
                            tex, 1f, 0f);
                        clear(javaTarget, w, h);
                        frozen.apply(0, depth, w, h, quad, params);
                        clear(nativeTarget, w, h);
                        port.apply(0, depth, w, h, quad, params);
                        assertEquals(fbo(nativeTarget), glGetInteger(GL_DRAW_FRAMEBUFFER_BINDING), "output rebound");
                        float[] a = read(javaTarget, w, h);
                        float[] b = read(nativeTarget, w, h);
                        String what = w + "x" + h + ", sun " + i + (tex != 0 ? ", transmittance" : "");
                        assertArrayEquals(a, b, what);
                        assertEquals(drawn[i], max(b) > 0.011f, what + ": drawn");
                    }
                }
                assertEquals(GL_NO_ERROR, glGetError());
            } finally {
                frozen.cleanup();
                port.cleanup();
                quad.cleanup();
                glDeleteTextures(depth);
                glDeleteTextures(transmittance);
                deleteTarget(javaTarget);
                deleteTarget(nativeTarget);
                glBindFramebuffer(GL_FRAMEBUFFER, 0);
            }
        }
    }

    // ---------------------------------------------------------------------------------------------

    /** A direction whose projection lands at NDC (x, y) for this view (rotation part only). */
    private static Vector3f towardScreen(Matrix4f view, float ndcX, float ndcY) {
        Vector3f inView = new Vector3f(ndcX * 0.7f, ndcY * 0.7f, -1f).normalize();
        return new Matrix4f(view).invert().transformDirection(inView).normalize();
    }

    /** Sky (depth 1) above a jagged ridge, as the scene leaves it. */
    private static int depthTexture(int w, int h) {
        FloatBuffer data = BufferUtils.createFloatBuffer(w * h);
        for (int y = 0; y < h; y++) {
            for (int x = 0; x < w; x++) {
                float ridge = h * (0.35f + 0.12f * (float) Math.sin(x * 0.21f) + 0.05f * ((x * 7) % 5));
                data.put(y > ridge ? 1f : 0.98f - 0.0005f * y);
            }
        }
        data.flip();
        int t = glGenTextures();
        glBindTexture(GL_TEXTURE_2D, t);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, w, h, 0, GL_DEPTH_COMPONENT, GL_FLOAT, data);
        filters(GL_NEAREST);
        return t;
    }

    /** Thin and thick cloud as the alpha a sky-transmittance texture carries. */
    private static int transmittanceTexture(int w, int h) {
        ByteBuffer data = BufferUtils.createByteBuffer(w * h * 4);
        for (int y = 0; y < h; y++) {
            for (int x = 0; x < w; x++) {
                data.put((byte) 0).put((byte) 0).put((byte) 0)
                    .put((byte) (int) (255 * (0.5f + 0.5f * Math.sin(x * 0.4f + y * 0.3f))));
            }
        }
        data.flip();
        int t = glGenTextures();
        glBindTexture(GL_TEXTURE_2D, t);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, data);
        filters(GL_LINEAR);
        return t;
    }

    private final java.util.Map<Integer, Integer> fbos = new java.util.HashMap<>();

    /** The HDR scene the shafts are added into, as the pipeline's (R11F_G11F_B10F). */
    private int sceneTarget(int w, int h) {
        int t = glGenTextures();
        glBindTexture(GL_TEXTURE_2D, t);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_R11F_G11F_B10F, w, h, 0, GL_RGB, GL_FLOAT, (FloatBuffer) null);
        filters(GL_LINEAR);
        int f = glGenFramebuffers();
        glBindFramebuffer(GL_FRAMEBUFFER, f);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t, 0);
        assertEquals(GL_FRAMEBUFFER_COMPLETE, glCheckFramebufferStatus(GL_FRAMEBUFFER));
        fbos.put(t, f);
        return t;
    }

    private int fbo(int texture) {
        return fbos.get(texture);
    }

    private void deleteTarget(int texture) {
        glDeleteFramebuffers(fbos.remove(texture));
        glDeleteTextures(texture);
    }

    private void clear(int target, int w, int h) {
        glBindFramebuffer(GL_FRAMEBUFFER, fbo(target));
        glViewport(0, 0, w, h);
        glClearColor(0.01f, 0.01f, 0.01f, 1f);
        glClear(GL_COLOR_BUFFER_BIT);
    }

    private float[] read(int target, int w, int h) {
        glBindFramebuffer(GL_READ_FRAMEBUFFER, fbo(target));
        FloatBuffer buffer = BufferUtils.createFloatBuffer(w * h * 3);
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glReadPixels(0, 0, w, h, GL_RGB, GL_FLOAT, buffer);
        float[] out = new float[w * h * 3];
        buffer.get(out);
        return out;
    }

    private static float max(float[] values) {
        float m = 0f;
        for (float v : values) m = Math.max(m, v);
        return m;
    }

    private static void filters(int filter) {
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
}
