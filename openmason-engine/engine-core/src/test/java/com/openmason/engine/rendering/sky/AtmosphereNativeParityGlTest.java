package com.openmason.engine.rendering.sky;

import com.openmason.engine.rendering.CendaRender;
import com.openmason.engine.rendering.gl.NativePassCheck;
import com.openmason.engine.rendering.postfx.FullscreenQuad;
import com.openmason.engine.rendering.postfx.PostFxFrameParams;
import com.openmason.engine.rendering.shaders.ShaderProgram;
import com.openmason.engine.rendering.shaders.ShaderResourceLoader;
import org.joml.Matrix4f;
import org.joml.Vector3f;
import org.junit.jupiter.api.AfterEach;
import org.junit.jupiter.api.BeforeEach;
import org.junit.jupiter.api.Test;
import org.lwjgl.opengl.GL;

import java.nio.ByteBuffer;
import java.nio.FloatBuffer;
import java.util.Arrays;

import static org.junit.jupiter.api.Assertions.assertArrayEquals;
import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertNotEquals;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;
import static org.lwjgl.glfw.GLFW.*;
import static org.lwjgl.opengl.GL33.*;

/**
 * The native render passes ({@code cx_*}, Cenda) against the Java passes they replaced (frozen copies of
 * OpenMason 21a677e2's {@code AtmosphereLuts}, {@code AtmosphereSettings}, {@code ToneMapPass}): the same shaders
 * and the same GL calls, so every table texel, every uniform the sky reads and every tone-mapped pixel must be
 * bit-identical, and the GL state each call restores must match. Needs a display: opt in with
 * {@code -Dopenmason.sky.gl=true}.
 */
class AtmosphereNativeParityGlTest {

    private static final float BOTTOM_RADIUS = 6360f;
    private long window;
    private NativePassCheck nativePasses;

    @BeforeEach
    void createContext() {
        assumeTrue(Boolean.getBoolean("openmason.sky.gl"), "opt in with -Dopenmason.sky.gl=true");
        assumeTrue(CendaRender.isAvailable(), () -> "Cenda render unavailable: " + CendaRender.unavailableReason());
        assertTrue(glfwInit(), "GLFW display unavailable");
        glfwDefaultWindowHints();
        glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
        glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
        glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);
        window = glfwCreateWindow(16, 16, "Atmosphere parity test", 0, 0);
        assertNotEquals(0, window);
        glfwMakeContextCurrent(window);
        GL.createCapabilities();
        nativePasses = NativePassCheck.start();
    }

    @AfterEach
    void destroyContext() {
        if (window == 0) return;
        nativePasses.stop();
        glfwDestroyWindow(window);
        window = 0;
        nativePasses.assertClean();
    }

    /** {sun y, moon y, view altitude km}: noon, golden hour, sunset, nautical dusk, moonlit night, high up, below the sea. */
    private static final float[][] FRAMES = {
        {0.95f, -0.95f, 0.064f},
        {0.25f, -0.25f, 0.064f},
        {0.0f, -0.02f, 0.0f},
        {-0.2f, 0.3f, 0.064f},
        {-0.6f, 0.8f, 0.064f},
        {0.5f, -0.4f, 3.5f},
        {0.4f, 0.4f, -0.01f},
    };

    @Test
    void theTablesMatchTheJavaPassesTexelForTexel() {
        FrozenAtmosphereLuts frozen = new FrozenAtmosphereLuts();
        try (CendaRender.Atmosphere atmosphere = CendaRender.createAtmosphere()) {
            int[] nativeTextures = atmosphere.textures();
            for (float[] frame : FRAMES) {
                float sunY = frame[0], moonY = frame[1], altitude = frame[2];
                Vector3f sun = direction(sunY);
                Vector3f moon = direction(moonY);
                frozen.update(FrozenAtmosphereSettings.earth(), sun, moon, BOTTOM_RADIUS + Math.max(altitude, 0.001f));
                atmosphere.update(sun.y, moon.y, altitude);
                assertEquals(BOTTOM_RADIUS + Math.max(altitude, 0.001f), atmosphere.viewHeight(), 0f);
                String at = " at " + Arrays.toString(frame);
                assertTexturesEqual(frozen.transmittanceTexture(), nativeTextures[0], "transmittance" + at);
                assertTexturesEqual(frozen.sunSkyViewTexture(), nativeTextures[1], "sun sky view" + at);
                assertTexturesEqual(frozen.moonSkyViewTexture(), nativeTextures[2], "moon sky view" + at);
                assertTrue(nonZero(nativeTextures[1]), "the sun's sky view is drawn" + at);
            }
        } finally {
            frozen.cleanup();
        }
    }

    @Test
    void updateRestoresTheGlStateItChangesAsTheJavaPassDid() {
        FrozenAtmosphereLuts frozen = new FrozenAtmosphereLuts();
        int fbo = glGenFramebuffers();
        int tex0 = glGenTextures();
        int tex1 = glGenTextures();
        int vao = glGenVertexArrays();
        ShaderProgram program = program("/shaders/postfx/fullscreen.vert", "/shaders/sky/atmosphere/transmittance_lut.frag");
        try (CendaRender.Atmosphere atmosphere = CendaRender.createAtmosphere()) {
            for (boolean nativeSide : new boolean[]{false, true}) {
                glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
                glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
                glViewport(1, 2, 13, 11);
                glEnable(GL_DEPTH_TEST);
                glEnable(GL_BLEND);
                glDisable(GL_CULL_FACE);
                glUseProgram(program.getProgramId());
                glBindVertexArray(vao);
                glActiveTexture(GL_TEXTURE0);
                glBindTexture(GL_TEXTURE_2D, tex0);
                glActiveTexture(GL_TEXTURE1);
                glBindTexture(GL_TEXTURE_2D, tex1);
                glActiveTexture(GL_TEXTURE5);
                int[] before = state();
                if (nativeSide) {
                    atmosphere.update(0.3f, -0.3f, 0.064f);
                } else {
                    frozen.update(FrozenAtmosphereSettings.earth(), direction(0.3f), direction(-0.3f), BOTTOM_RADIUS + 0.064f);
                }
                assertArrayEquals(before, state(), (nativeSide ? "native" : "java") + " update restores the state");
                assertEquals(GL_NO_ERROR, glGetError());
            }
        } finally {
            frozen.cleanup();
            program.cleanup();
            glDeleteFramebuffers(fbo);
            glDeleteTextures(tex0);
            glDeleteTextures(tex1);
            glDeleteVertexArrays(vao);
            glUseProgram(0);
            glBindVertexArray(0);
        }
    }

    @Test
    void bindSetsWhatTheSkyReadsAndUnbindRestoresTheUnits() {
        ShaderProgram javaSide = program("/shaders/sky/sky.vert", "/shaders/sky/sky.frag");
        ShaderProgram nativeSide = program("/shaders/sky/sky.vert", "/shaders/sky/sky.frag");
        int[] previous = {glGenTextures(), glGenTextures(), glGenTextures()};
        try (CendaRender.Atmosphere atmosphere = CendaRender.createAtmosphere()) {
            atmosphere.update(0.3f, -0.3f, 0.2f);
            // What SkyRenderer set before the port: the settings, viewHeight and the three samplers on units 1-3.
            javaSide.bind();
            FrozenAtmosphereSettings.earth().applyTo(javaSide);
            javaSide.setFloat("viewHeight", BOTTOM_RADIUS + 0.2f);
            javaSide.setInt("transmittanceLut", 1);
            javaSide.setInt("sunSkyView", 2);
            javaSide.setInt("moonSkyView", 3);

            for (int i = 0; i < 3; i++) {
                glActiveTexture(GL_TEXTURE1 + i);
                glBindTexture(GL_TEXTURE_2D, previous[i]);
            }
            glActiveTexture(GL_TEXTURE7);
            nativeSide.bind();
            atmosphere.bind(nativeSide.getProgramId(), 1);
            int[] tables = atmosphere.textures();
            for (int i = 0; i < 3; i++) {
                glActiveTexture(GL_TEXTURE1 + i);
                assertEquals(tables[i], glGetInteger(GL_TEXTURE_BINDING_2D), "table bound on unit " + (1 + i));
            }
            // The uniforms the sky program keeps (the driver drops those sky.frag never reads, on both sides).
            int compared = 0;
            for (String name : new String[]{"uBottomRadius", "uTopRadius", "uRayleighScaleHeight", "uMieScaleHeight",
                "uMieG", "uOzoneCenter", "uOzoneWidth", "viewHeight"}) {
                if (uniformKept(javaSide, nativeSide, name)) {
                    assertEquals(uniformF(javaSide, name, 1)[0], uniformF(nativeSide, name, 1)[0], 0f, name);
                    compared++;
                }
            }
            for (String name : new String[]{"uRayleighScattering", "uMieScattering", "uMieAbsorption", "uOzoneAbsorption",
                "uGroundAlbedo"}) {
                if (uniformKept(javaSide, nativeSide, name)) {
                    assertArrayEquals(uniformF(javaSide, name, 3), uniformF(nativeSide, name, 3), 0f, name);
                    compared++;
                }
            }
            assertTrue(uniformKept(javaSide, nativeSide, "uBottomRadius") && uniformKept(javaSide, nativeSide, "viewHeight"),
                "the sky reads the planet's radius and the eye's height");
            assertTrue(compared >= 3, "only " + compared + " atmosphere uniforms compared");
            for (String name : new String[]{"transmittanceLut", "sunSkyView", "moonSkyView"}) {
                assertEquals(glGetUniformi(javaSide.getProgramId(), glGetUniformLocation(javaSide.getProgramId(), name)),
                    glGetUniformi(nativeSide.getProgramId(), glGetUniformLocation(nativeSide.getProgramId(), name)), name);
            }
            atmosphere.unbind();
            assertEquals(GL_TEXTURE7, glGetInteger(GL_ACTIVE_TEXTURE), "the active unit is restored");
            for (int i = 0; i < 3; i++) {
                glActiveTexture(GL_TEXTURE1 + i);
                assertEquals(previous[i], glGetInteger(GL_TEXTURE_BINDING_2D), "unit " + (1 + i) + " restored");
            }
            assertEquals(GL_NO_ERROR, glGetError());
        } finally {
            javaSide.cleanup();
            nativeSide.cleanup();
            glDeleteTextures(previous);
            glUseProgram(0);
        }
    }

    @Test
    void theToneMapMatchesTheJavaPassPixelForPixel() {
        final int w = 64, h = 32;
        int scene = glGenTextures();
        glBindTexture(GL_TEXTURE_2D, scene);
        FloatBuffer pixels = org.lwjgl.BufferUtils.createFloatBuffer(w * h * 3);
        for (int y = 0; y < h; y++) {
            for (int x = 0; x < w; x++) {
                // Dark to far brighter than white, every hue: the toe, the shoulder and the night grade.
                float v = (float) Math.pow(x / (float) (w - 1), 3) * 6f;
                pixels.put(v * (0.2f + 0.8f * (y % 4) / 3f)).put(v * (0.3f + 0.7f * ((y / 4) % 4) / 3f)).put(v * (1f - y / (float) h));
            }
        }
        pixels.flip();
        glTexImage2D(GL_TEXTURE_2D, 0, GL_R11F_G11F_B10F, w, h, 0, GL_RGB, GL_FLOAT, pixels);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        int javaTarget = target(w, h);
        int nativeTarget = target(w, h);
        FullscreenQuad quad = new FullscreenQuad();
        FrozenToneMapPass frozen = new FrozenToneMapPass();
        try (CendaRender.ToneMap toneMap = CendaRender.createToneMap()) {
            for (float[] grade : new float[][]{{0.82f, 0f}, {1.7f, 0.6f}, {3.9f, 1f}}) {
                glBindFramebuffer(GL_FRAMEBUFFER, fbo(javaTarget));
                glViewport(0, 0, w, h);
                frozen.draw(scene, quad, params(grade[0], grade[1]));
                glBindFramebuffer(GL_FRAMEBUFFER, fbo(nativeTarget));
                glViewport(0, 0, w, h);
                glEnable(GL_DEPTH_TEST);
                glEnable(GL_BLEND);
                toneMap.draw(scene, grade[0], grade[1]);
                assertTrue(!glIsEnabled(GL_DEPTH_TEST) && !glIsEnabled(GL_BLEND), "depth test and blending left off");
                assertEquals(GL_FALSE, glGetInteger(GL_DEPTH_WRITEMASK), "depth writes off");
                assertEquals(0, glGetInteger(GL_CURRENT_PROGRAM), "no program");
                assertEquals(GL_TEXTURE0, glGetInteger(GL_ACTIVE_TEXTURE), "unit 0 active");
                assertEquals(0, glGetInteger(GL_TEXTURE_BINDING_2D), "no texture on unit 0");
                assertEquals(0, glGetInteger(GL_VERTEX_ARRAY_BINDING), "no vertex array");
                byte[] javaPixels = read(fbo(javaTarget), w, h);
                byte[] nativePixels = read(fbo(nativeTarget), w, h);
                assertArrayEquals(javaPixels, nativePixels, "tone map at exposure " + grade[0] + ", night " + grade[1]);
                java.util.Set<Byte> levels = new java.util.HashSet<>();
                for (byte b : nativePixels) levels.add(b);
                assertTrue(levels.size() > 64, "the gradient is drawn (" + levels.size() + " levels)");
            }
            assertEquals(GL_NO_ERROR, glGetError());
        } finally {
            frozen.cleanup();
            quad.cleanup();
            glDeleteTextures(scene);
            deleteTarget(javaTarget);
            deleteTarget(nativeTarget);
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
        }
    }

    // ---------------------------------------------------------------------------------------------

    private static Vector3f direction(float y) {
        return new Vector3f((float) Math.sqrt(Math.max(0f, 1f - y * y)), y, 0f);
    }

    private static PostFxFrameParams params(float exposure, float night) {
        return new PostFxFrameParams(new Matrix4f(), new Matrix4f(), new Vector3f(0, 1, 0), new Vector3f(1f), 0f, 0,
            exposure, night);
    }

    private static ShaderProgram program(String vert, String frag) {
        ShaderProgram p = new ShaderProgram();
        p.createVertexShader(ShaderResourceLoader.load(vert));
        p.createFragmentShader(ShaderResourceLoader.load(frag));
        p.link();
        return p;
    }

    /** Whether both programs keep {@code name} (the same source, so the driver keeps it in both or neither). */
    private static boolean uniformKept(ShaderProgram a, ShaderProgram b, String name) {
        boolean kept = glGetUniformLocation(a.getProgramId(), name) >= 0;
        assertEquals(kept, glGetUniformLocation(b.getProgramId(), name) >= 0, name);
        return kept;
    }

    private static float[] uniformF(ShaderProgram p, String name, int count) {
        int location = glGetUniformLocation(p.getProgramId(), name);
        assertTrue(location >= 0, "the sky declares and uses " + name);
        float[] out = new float[count];
        glGetUniformfv(p.getProgramId(), location, out);
        return out;
    }

    private static int[] state() {
        int[] viewport = new int[4];
        glGetIntegerv(GL_VIEWPORT, viewport);
        int active = glGetInteger(GL_ACTIVE_TEXTURE);
        glActiveTexture(GL_TEXTURE0);
        int unit0 = glGetInteger(GL_TEXTURE_BINDING_2D);
        glActiveTexture(GL_TEXTURE1);
        int unit1 = glGetInteger(GL_TEXTURE_BINDING_2D);
        glActiveTexture(active);
        return new int[]{glGetInteger(GL_DRAW_FRAMEBUFFER_BINDING), glGetInteger(GL_READ_FRAMEBUFFER_BINDING),
            viewport[0], viewport[1], viewport[2], viewport[3],
            glIsEnabled(GL_DEPTH_TEST) ? 1 : 0, glIsEnabled(GL_BLEND) ? 1 : 0, glIsEnabled(GL_CULL_FACE) ? 1 : 0,
            glGetInteger(GL_CURRENT_PROGRAM), glGetInteger(GL_VERTEX_ARRAY_BINDING), active, unit0, unit1};
    }

    private static void assertTexturesEqual(int expected, int actual, String what) {
        assertArrayEquals(texels(expected), texels(actual), what);
    }

    private static boolean nonZero(int texture) {
        for (float v : texels(texture)) {
            if (v != 0f) return true;
        }
        return false;
    }

    private static float[] texels(int texture) {
        glBindTexture(GL_TEXTURE_2D, texture);
        int w = glGetTexLevelParameteri(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH);
        int h = glGetTexLevelParameteri(GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT);
        float[] out = new float[w * h * 4];
        glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_FLOAT, out);
        glBindTexture(GL_TEXTURE_2D, 0);
        return out;
    }

    /** An RGBA8 colour texture in a framebuffer; returns the texture, whose framebuffer {@link #fbo} finds. */
    private final java.util.Map<Integer, Integer> fbos = new java.util.HashMap<>();

    private int target(int w, int h) {
        int tex = glGenTextures();
        glBindTexture(GL_TEXTURE_2D, tex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, (ByteBuffer) null);
        glBindTexture(GL_TEXTURE_2D, 0);
        int fbo = glGenFramebuffers();
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
        assertEquals(GL_FRAMEBUFFER_COMPLETE, glCheckFramebufferStatus(GL_FRAMEBUFFER));
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        fbos.put(tex, fbo);
        return tex;
    }

    private int fbo(int target) {
        return fbos.get(target);
    }

    private void deleteTarget(int target) {
        glDeleteFramebuffers(fbos.remove(target));
        glDeleteTextures(target);
    }

    private static byte[] read(int fbo, int w, int h) {
        glBindFramebuffer(GL_READ_FRAMEBUFFER, fbo);
        ByteBuffer out = org.lwjgl.BufferUtils.createByteBuffer(w * h * 4);
        glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, out);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
        byte[] bytes = new byte[w * h * 4];
        out.get(bytes);
        return bytes;
    }
}
