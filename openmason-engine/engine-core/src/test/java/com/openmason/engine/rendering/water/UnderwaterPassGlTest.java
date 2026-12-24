package com.openmason.engine.rendering.water;

import com.openmason.engine.rendering.CendaRender;
import com.openmason.engine.rendering.gl.NativePassCheck;
import com.openmason.engine.rendering.shaders.ShaderProgram;
import org.joml.Matrix4f;
import org.joml.Vector3f;
import org.junit.jupiter.api.AfterEach;
import org.junit.jupiter.api.BeforeEach;
import org.junit.jupiter.api.Test;
import org.lwjgl.opengl.GL;

import java.nio.ByteBuffer;

import static org.junit.jupiter.api.Assertions.assertArrayEquals;
import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertNotEquals;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;
import static org.lwjgl.glfw.GLFW.*;
import static org.lwjgl.opengl.GL33.*;

/**
 * The native underwater pass ({@code cx_underwater_*}) on a real context, without any game: a grey wall seen
 * through still water. Proves the pass shades each pixel with the closed-form fog ({@code cx_underwater_fog}, to
 * the number), fills what nothing was drawn to with the water's own light, leaves depth alone and restores the GL
 * state it changes. Needs a display: opt in with {@code -Dopenmason.water.gl=true}.
 */
class UnderwaterPassGlTest {

    private static final int SIZE = 64;
    private static final float GAMMA = 2.2f;
    private static final float WALL = 0.7f;
    private static final float EYE_DEPTH = 6f;

    private static final String FLAT_VERT = """
        #version 330 core
        layout (location = 0) in vec3 aPos;
        uniform mat4 uProjection;
        uniform mat4 uView;
        void main() { gl_Position = uProjection * uView * vec4(aPos, 1.0); }
        """;
    private static final String FLAT_FRAG = """
        #version 330 core
        uniform vec3 uColor;
        out vec4 fragColor;
        void main() { fragColor = vec4(uColor, 1.0); }
        """;

    private long window;
    private NativePassCheck nativePasses;
    private int fbo, colorTexture, depthTexture, vao, vbo;
    private ShaderProgram flatProgram;
    private CendaRender.Underwater underwater;
    private final Matrix4f projection = new Matrix4f().perspective((float) Math.toRadians(60), 1f, 0.1f, 500f);
    /** At the origin looking along -Z, level. */
    private final Matrix4f view = new Matrix4f();

    @BeforeEach
    void createContext() {
        assumeTrue(Boolean.getBoolean("openmason.water.gl"), "opt in with -Dopenmason.water.gl=true");
        assumeTrue(CendaRender.isAvailable(), () -> "Cenda render unavailable: " + CendaRender.unavailableReason());
        assertTrue(glfwInit(), "GLFW display unavailable");
        glfwDefaultWindowHints();
        glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
        glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
        glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);
        window = glfwCreateWindow(16, 16, "Underwater pass test", 0, 0);
        assertNotEquals(0, window);
        glfwMakeContextCurrent(window);
        GL.createCapabilities();
        nativePasses = NativePassCheck.start();

        colorTexture = glGenTextures();
        glBindTexture(GL_TEXTURE_2D, colorTexture);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA16F, SIZE, SIZE, 0, GL_RGBA, GL_FLOAT, (ByteBuffer) null);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        depthTexture = glGenTextures();
        glBindTexture(GL_TEXTURE_2D, depthTexture);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, SIZE, SIZE, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT,
            (ByteBuffer) null);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glBindTexture(GL_TEXTURE_2D, 0);
        fbo = glGenFramebuffers();
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, colorTexture, 0);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, depthTexture, 0);
        assertEquals(GL_FRAMEBUFFER_COMPLETE, glCheckFramebufferStatus(GL_FRAMEBUFFER));
        glViewport(0, 0, SIZE, SIZE);

        vao = glGenVertexArrays();
        vbo = glGenBuffers();
        glBindVertexArray(vao);
        glBindBuffer(GL_ARRAY_BUFFER, vbo);
        glVertexAttribPointer(0, 3, GL_FLOAT, false, 12, 0L);
        glEnableVertexAttribArray(0);
        glBindVertexArray(0);

        flatProgram = new ShaderProgram();
        flatProgram.createVertexShader(FLAT_VERT);
        flatProgram.createFragmentShader(FLAT_FRAG);
        flatProgram.link();
        underwater = CendaRender.createUnderwater();
    }

    @AfterEach
    void destroyContext() {
        if (window == 0) return;
        if (underwater != null) underwater.close();
        if (flatProgram != null) flatProgram.cleanup();
        nativePasses.stop();
        glfwDestroyWindow(window);
        window = 0;
        nativePasses.assertClean();
    }

    /** Clears to nothing (depth 1) and, with {@code wallZ} finite, draws a grey wall across the view at that z. */
    private void drawScene(float wallZ) {
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glViewport(0, 0, SIZE, SIZE);
        glDisable(GL_BLEND);
        glDisable(GL_CULL_FACE);
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(GL_LESS);
        glDepthMask(true);
        glClearColor(0f, 0f, 0f, 1f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        if (!Float.isFinite(wallZ)) return;
        float r = 400f;
        float[] v = {-r, -r, wallZ, r, -r, wallZ, r, r, wallZ, -r, -r, wallZ, r, r, wallZ, -r, r, wallZ};
        glBindBuffer(GL_ARRAY_BUFFER, vbo);
        glBufferData(GL_ARRAY_BUFFER, v, GL_DYNAMIC_DRAW);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        flatProgram.bind();
        flatProgram.setMat4("uProjection", projection);
        flatProgram.setMat4("uView", view);
        flatProgram.setVec3("uColor", new Vector3f(WALL));
        glBindVertexArray(vao);
        glDrawArrays(GL_TRIANGLES, 0, 6);
        glBindVertexArray(0);
        flatProgram.unbind();
    }

    private UnderwaterFrame frame() {
        UnderwaterFrame f = new UnderwaterFrame();
        f.projection.set(projection);
        f.view.set(view);
        f.camera.set(0f);
        f.surfaceY = EYE_DEPTH;
        f.sunDirection.set(0f, 1f, 0f);
        f.sunColor.set(0f);
        f.ambient = 1f;
        f.sceneDepthUnit = 9;
        f.sceneColorUnit = 10;
        return f;
    }

    /** Extinction and in-scatter only: no caustics, shafts or wobble. */
    private UnderwaterSettings plain() {
        UnderwaterSettings s = CendaRender.underwaterDefaults();
        s.causticsStrength = 0f;
        s.shaftStrength = 0f;
        s.shaftSteps = 0;
        s.distortion = 0f;
        return s;
    }

    private float[] pixel(int x, int y) {
        glBindFramebuffer(GL_READ_FRAMEBUFFER, fbo);
        float[] rgba = new float[4];
        glReadPixels(x, y, 1, 1, GL_RGBA, GL_FLOAT, rgba);
        return rgba;
    }

    private float depth(int x, int y) {
        glBindFramebuffer(GL_READ_FRAMEBUFFER, fbo);
        float[] d = new float[1];
        glReadPixels(x, y, 1, 1, GL_DEPTH_COMPONENT, GL_FLOAT, d);
        return d[0];
    }

    private static float toLinear(float working) {
        return (float) Math.pow(Math.max(working, 0f), GAMMA);
    }

    /** What the pass should show for a level look at something `distance` blocks away. */
    private static float[] expected(UnderwaterSettings s, float behindWorking, float distance) {
        float[] fog = CendaRender.underwaterFog(s, EYE_DEPTH, 0f, distance);
        float[] out = new float[3];
        for (int c = 0; c < 3; c++) {
            float scatter = toLinear(s.scatterColor[c] * 0.55f);
            out[c] = (float) Math.pow(toLinear(behindWorking) * fog[c] + scatter * fog[3 + c], 1.0 / GAMMA);
        }
        return out;
    }

    @Test
    void aWallFadesIntoTheWaterByItsDistance() {
        UnderwaterSettings s = plain();
        underwater.settings(s);
        float[] previous = null;
        for (float distance : new float[] {2f, 10f, 40f}) {
            drawScene(-distance);
            float wallDepth = depth(SIZE / 2, SIZE / 2);
            underwater.draw(frame());
            assertEquals(GL_NO_ERROR, glGetError());
            float[] got = pixel(SIZE / 2, SIZE / 2);
            assertArrayEquals(expected(s, WALL, distance), java.util.Arrays.copyOf(got, 3), 0.012f,
                "a wall " + distance + " blocks away");
            assertEquals(wallDepth, depth(SIZE / 2, SIZE / 2), 0f, "depth is not written");
            if (previous != null) assertTrue(got[0] < previous[0], "red drains with distance");
            previous = got;
        }
    }

    @Test
    void whatNothingWasDrawnToIsWaterToTheEndOfSight() {
        UnderwaterSettings s = plain();
        underwater.settings(s);
        drawScene(Float.NaN);
        underwater.draw(frame());
        float[] got = pixel(SIZE / 2, SIZE / 2);
        assertArrayEquals(expected(s, 0f, 4096f), java.util.Arrays.copyOf(got, 3), 0.012f);
        // Looking up, the ray is water only as far as the surface: brighter per block, but a short path.
        float[] up = pixel(SIZE / 2, SIZE - 2);
        float[] down = pixel(SIZE / 2, 1);
        assertTrue(up[2] < got[2], "an upward ray leaves the water after a few blocks: " + up[2] + " vs " + got[2]);
        assertTrue(down[2] < got[2], "a downward ray runs into the dark: " + down[2] + " vs " + got[2]);
    }

    /** Bright shafts over a lit wall: sun overhead, strong shafts and caustics. */
    private UnderwaterSettings sunny() {
        UnderwaterSettings s = CendaRender.underwaterDefaults();
        s.causticsStrength = 1f;
        s.shaftStrength = 4f;
        s.shaftSteps = 16;
        s.distortion = 0f;
        return s;
    }

    private ShaderProgram hosted(String hook) {
        ShaderProgram p = new ShaderProgram();
        p.createVertexShader(UnderwaterShaderSource.vertex());
        p.createFragmentShader(UnderwaterShaderSource.fragment(new WaterShaderExtension(hook)));
        p.link();
        return p;
    }

    private float sumOfRow(int y) {
        float sum = 0f;
        for (int x = 0; x < SIZE; x++) {
            float[] p = pixel(x, y);
            sum += p[0] + p[1] + p[2];
        }
        return sum;
    }

    @Test
    void shaftsAndCausticsAppearOnlyWhereTheHostSaysTheSunReaches() {
        UnderwaterFrame f = frame();
        f.sunColor.set(1f);
        UnderwaterSettings sunny = sunny();
        UnderwaterSettings dark = sunny();
        dark.shaftStrength = 0f;
        dark.shaftSteps = 0;
        dark.causticsStrength = 0f;

        float[] rows = new float[4];
        ShaderProgram lit = hosted("""
            #define UNDERWATER_HOST_SUN_VISIBILITY
            float underwaterSunVisibility(vec3 pos) { return 1.0; }
            """);
        ShaderProgram shadowed = hosted("""
            #define UNDERWATER_HOST_SUN_VISIBILITY
            uniform float uHostSun;
            float underwaterSunVisibility(vec3 pos) { return uHostSun; }
            """);
        try {
            int y = SIZE / 2;
            underwater.settings(sunny);
            drawScene(-12f);
            underwater.draw(f);
            rows[0] = sumOfRow(y);                       // the pass's own program
            drawScene(-12f);
            underwater.draw(lit.getProgramId(), f);
            rows[1] = sumOfRow(y);                       // a host program, sun everywhere
            drawScene(-12f);
            shadowed.bind();
            shadowed.setFloat("uHostSun", 0f);
            shadowed.unbind();
            underwater.draw(shadowed.getProgramId(), f);
            rows[2] = sumOfRow(y);                       // a host program, sun nowhere
            assertEquals(GL_NO_ERROR, glGetError());
            underwater.settings(dark);
            drawScene(-12f);
            underwater.draw(f);
            rows[3] = sumOfRow(y);                       // no shafts or caustics at all
        } finally {
            lit.cleanup();
            shadowed.cleanup();
        }
        assertEquals(rows[0], rows[1], 1e-3f, "a host hook returning 1 is the default");
        assertTrue(rows[0] > rows[3] * 1.02f, "the sun adds light: " + rows[0] + " vs " + rows[3]);
        assertEquals(rows[3], rows[2], 1e-3f, "in shadow the water is as without shafts or caustics");
    }

    private static int[] state() {
        int[] s = new int[12];
        int i = 0;
        s[i++] = glIsEnabled(GL_DEPTH_TEST) ? 1 : 0;
        s[i++] = glIsEnabled(GL_CULL_FACE) ? 1 : 0;
        s[i++] = glIsEnabled(GL_BLEND) ? 1 : 0;
        s[i++] = glGetBoolean(GL_DEPTH_WRITEMASK) ? 1 : 0;
        s[i++] = glGetInteger(GL_CURRENT_PROGRAM);
        s[i++] = glGetInteger(GL_VERTEX_ARRAY_BINDING);
        s[i++] = glGetInteger(GL_DRAW_FRAMEBUFFER_BINDING);
        s[i++] = glGetInteger(GL_READ_FRAMEBUFFER_BINDING);
        int active = glGetInteger(GL_ACTIVE_TEXTURE);
        s[i++] = active;
        glActiveTexture(GL_TEXTURE9);
        s[i++] = glGetInteger(GL_TEXTURE_BINDING_2D);
        glActiveTexture(GL_TEXTURE10);
        s[i++] = glGetInteger(GL_TEXTURE_BINDING_2D);
        glActiveTexture(active);
        s[i] = glGetInteger(GL_DEPTH_FUNC);
        return s;
    }

    @Test
    void thePassRestoresTheGlStateItChanges() {
        underwater.settings(plain());
        drawScene(-5f);
        int tex9 = glGenTextures(), tex10 = glGenTextures();
        glEnable(GL_DEPTH_TEST);
        glEnable(GL_CULL_FACE);
        glEnable(GL_BLEND);
        glDepthMask(true);
        glUseProgram(flatProgram.getProgramId());
        glBindVertexArray(vao);
        glActiveTexture(GL_TEXTURE9);
        glBindTexture(GL_TEXTURE_2D, tex9);
        glActiveTexture(GL_TEXTURE10);
        glBindTexture(GL_TEXTURE_2D, tex10);
        glActiveTexture(GL_TEXTURE4);
        int[] before = state();
        underwater.draw(frame());
        assertArrayEquals(before, state());
        assertEquals(GL_NO_ERROR, glGetError());
        glUseProgram(0);
        glBindVertexArray(0);
        glDisable(GL_BLEND);
        glDisable(GL_CULL_FACE);
        glDeleteTextures(tex9);
        glDeleteTextures(tex10);
    }
}
