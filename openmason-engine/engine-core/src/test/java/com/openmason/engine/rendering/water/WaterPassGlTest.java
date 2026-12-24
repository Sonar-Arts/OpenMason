package com.openmason.engine.rendering.water;

import com.openmason.engine.rendering.CendaRender;
import com.openmason.engine.rendering.gl.NativePassCheck;
import com.openmason.engine.rendering.shaders.ShaderProgram;
import org.joml.Matrix4f;
import org.junit.jupiter.api.AfterEach;
import org.junit.jupiter.api.BeforeEach;
import org.junit.jupiter.api.Test;
import org.lwjgl.opengl.GL;

import java.nio.ByteBuffer;

import static org.junit.jupiter.api.Assertions.assertArrayEquals;
import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertNotEquals;
import static org.junit.jupiter.api.Assertions.assertThrows;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;
import static org.lwjgl.glfw.GLFW.*;
import static org.lwjgl.opengl.GL33.*;

/**
 * The native water pass ({@code cx_water_*}) on a real context, without any game: a flat sheet of water over a
 * coloured floor in an HDR target. Proves the pass copies the scene, shades one opaque layer from it (Beer-Lambert
 * through the water, to the number), leaves the water's depth behind, mirrors the sky at a grazing angle,
 * dissolves with the LOD fade and restores the GL state it changes. Needs a display: opt in with
 * {@code -Dopenmason.water.gl=true}.
 */
class WaterPassGlTest {

    private static final int SIZE = 64;
    private static final float GAMMA = 2.2f;
    private static final float[] FLOOR = {0.8f, 0.6f, 0.4f};

    /** A flat mesh at attribute 0 (world positions), every varying the fragment stage reads. */
    private static final String WATER_VERT = """
        #version 330 core
        layout (location = 0) in vec3 aPos;
        uniform mat4 uProjection;
        uniform mat4 uView;
        uniform float uTestDepth;
        out vec3 vWorldPos;
        out vec3 vViewPos;
        out vec3 vNormal;
        out float vFalling;
        flat out float vWaterDepth;
        flat out float vFlow;
        void main() {
            vec4 viewPos = uView * vec4(aPos, 1.0);
            gl_Position = uProjection * viewPos;
            vWorldPos = aPos;
            vViewPos = viewPos.xyz;
            vNormal = vec3(0.0, 1.0, 0.0);
            vFalling = 0.0;
            vWaterDepth = uTestDepth;
            vFlow = 0.0;
        }
        """;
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
    private int fbo, colorTexture, depthTexture;
    private int vao, vbo;
    private ShaderProgram waterProgram, flatProgram;
    private CendaRender.Water water;
    private final Matrix4f projection = new Matrix4f().perspective((float) Math.toRadians(60), 1f, 0.1f, 500f);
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
        window = glfwCreateWindow(16, 16, "Water pass test", 0, 0);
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

        waterProgram = new ShaderProgram();
        waterProgram.createVertexShader(WATER_VERT);
        waterProgram.createFragmentShader(WaterShaderSource.fragment());
        waterProgram.link();
        flatProgram = new ShaderProgram();
        flatProgram.createVertexShader(FLAT_VERT);
        flatProgram.createFragmentShader(FLAT_FRAG);
        flatProgram.link();
        water = CendaRender.createWater();
    }

    @AfterEach
    void destroyContext() {
        if (window == 0) return;
        if (water != null) water.close();
        if (waterProgram != null) waterProgram.cleanup();
        if (flatProgram != null) flatProgram.cleanup();
        nativePasses.stop();
        glfwDestroyWindow(window);
        window = 0;
        nativePasses.assertNothingLeft();
    }

    /** A horizontal square of half-size {@code r} at height {@code y}, wound counter-clockwise seen from above. */
    private void square(float y, float r) {
        float[] v = {-r, y, r, r, y, r, r, y, -r, -r, y, r, r, y, -r, -r, y, -r};
        glBindBuffer(GL_ARRAY_BUFFER, vbo);
        glBufferData(GL_ARRAY_BUFFER, v, GL_DYNAMIC_DRAW);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
    }

    private void drawSquare() {
        glBindVertexArray(vao);
        glDrawArrays(GL_TRIANGLES, 0, 6);
        glBindVertexArray(0);
    }

    /** Clears to the sky (depth 1) and, with {@code floorY} finite, draws the floor. */
    private void drawScene(float floorY) {
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glViewport(0, 0, SIZE, SIZE);
        glDisable(GL_BLEND);
        glDisable(GL_CULL_FACE);
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(GL_LESS);
        glDepthMask(true);
        glClearColor(0f, 0f, 0f, 1f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        if (Float.isFinite(floorY)) {
            flatProgram.bind();
            flatProgram.setMat4("uProjection", projection);
            flatProgram.setMat4("uView", view);
            flatProgram.setVec3("uColor", new org.joml.Vector3f(FLOOR[0], FLOOR[1], FLOOR[2]));
            square(floorY, 400f);
            drawSquare();
            flatProgram.unbind();
        }
    }

    private WaterFrame frame() {
        WaterFrame f = new WaterFrame();
        f.projection.set(projection);
        f.view.set(view);
        view.invert(new Matrix4f()).getTranslation(f.camera);
        f.sunDirection.set(0f, 1f, 0f);
        f.sunColor.set(0f);
        f.ambient = 1f;
        f.skyHorizon.set(0.9f, 0.9f, 0.9f);
        f.skyZenith.set(0.9f, 0.9f, 0.9f);
        f.flags = 0;
        f.sceneDepthUnit = 9;
        f.sceneColorUnit = 10;
        return f;
    }

    /** Still, clear, mirrorless water: what is left is absorption and the body's scatter. */
    private WaterSettings plainWater() {
        WaterSettings s = CendaRender.waterDefaults();
        s.waves = new WaterSettings.Wave[0];
        s.detailStrength = 0f;
        s.reflectionStrength = 0f;
        s.foamStrength = 0f;
        s.causticsStrength = 0f;
        s.scatterSun = 0f;
        s.ssrSteps = 0;
        return s;
    }

    private void drawWater(WaterFrame f, float fade) {
        water.begin(waterProgram.getProgramId(), f);
        waterProgram.setFloat("uTestDepth", 4f);
        water.fade(fade);
        square(0f, 300f);
        drawSquare();
        water.colorStage();
        drawSquare();
        water.end();
        nativePasses.assertRan();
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

    /** Straight down through {@code depth} blocks of still water: Beer-Lambert, per channel, to the number. */
    @Test
    void waterDimsTheFloorByItsThickness() {
        view.setLookAt(0f, 6f, 0f, 0f, 0f, 0f, 0f, 0f, -1f);
        WaterSettings s = plainWater();
        water.settings(s);
        float[] previous = null;
        for (float depth : new float[] {0.5f, 2f, 8f}) {
            drawScene(-depth);
            float floorDepth = depth(SIZE / 2, SIZE / 2);
            assertArrayEquals(FLOOR, java.util.Arrays.copyOf(pixel(SIZE / 2, SIZE / 2), 3), 1e-3f);
            drawWater(frame(), 1f);
            assertEquals(GL_NO_ERROR, glGetError());
            float[] got = pixel(SIZE / 2, SIZE / 2);
            float body = 1f - (float) Math.exp(-s.scatterDensity * depth);
            for (int c = 0; c < 3; c++) {
                float through = toLinear(FLOOR[c]) * (float) Math.exp(-s.absorption[c] * depth) * (1f - body);
                float scatter = toLinear(s.scatterColor[c] * 0.55f) * body;
                float expected = (float) Math.pow(through + scatter, 1.0 / GAMMA);
                assertEquals(expected, got[c], 0.01f, "channel " + c + " through " + depth + " blocks");
            }
            assertEquals(1f, got[3], 0f, "the surface is opaque");
            assertTrue(depth(SIZE / 2, SIZE / 2) < floorDepth, "the water's depth is left in the buffer");
            if (previous != null) assertTrue(got[0] < previous[0], "red dies with depth");
            previous = got;
        }
    }

    @Test
    void theSceneCopiesHoldWhatWasBehindTheWater() {
        view.setLookAt(0f, 6f, 0f, 0f, 0f, 0f, 0f, 0f, -1f);
        water.settings(plainWater());
        drawScene(-3f);
        float floorDepth = depth(SIZE / 2, SIZE / 2);
        drawWater(frame(), 1f);
        int[] copies = water.textures();
        assertNotEquals(0, copies[0]);
        assertNotEquals(0, copies[1]);
        int read = glGenFramebuffers();
        glBindFramebuffer(GL_READ_FRAMEBUFFER, read);
        glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, copies[1], 0);
        glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, copies[0], 0);
        float[] rgba = new float[4];
        glReadPixels(SIZE / 2, SIZE / 2, 1, 1, GL_RGBA, GL_FLOAT, rgba);
        assertArrayEquals(FLOOR, java.util.Arrays.copyOf(rgba, 3), 1e-3f);
        float[] d = new float[1];
        glReadPixels(SIZE / 2, SIZE / 2, 1, 1, GL_DEPTH_COMPONENT, GL_FLOAT, d);
        assertEquals(floorDepth, d[0], 1e-6f);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
        glDeleteFramebuffers(read);
    }

    /** At a grazing angle with nothing behind it but sky, the surface is a mirror of the sky. */
    @Test
    void grazingWaterMirrorsTheSky() {
        view.setLookAt(0f, 0.4f, 0f, 0f, 0f, -40f, 0f, 1f, 0f);
        WaterSettings mirrorless = plainWater();
        WaterSettings mirror = plainWater();
        mirror.reflectionStrength = 1f;
        int x = SIZE / 2, y = SIZE / 2 - 3; // just under the horizon
        water.settings(mirrorless);
        drawScene(Float.NaN);
        drawWater(frame(), 1f);
        float[] dull = pixel(x, y);
        water.settings(mirror);
        drawScene(Float.NaN);
        drawWater(frame(), 1f);
        float[] bright = pixel(x, y);
        assertEquals(GL_NO_ERROR, glGetError());
        for (int c = 0; c < 3; c++) {
            assertTrue(bright[c] > dull[c] + 0.15f, "channel " + c + ": " + bright[c] + " vs " + dull[c]);
            assertTrue(bright[c] <= 0.9f + 1e-3f, "no brighter than the sky it mirrors");
        }
    }

    @Test
    void aFadedOutMeshDrawsNothing() {
        view.setLookAt(0f, 6f, 0f, 0f, 0f, 0f, 0f, 0f, -1f);
        water.settings(plainWater());
        drawScene(-3f);
        float floorDepth = depth(SIZE / 2, SIZE / 2);
        drawWater(frame(), 0f);
        assertArrayEquals(FLOOR, java.util.Arrays.copyOf(pixel(SIZE / 2, SIZE / 2), 3), 1e-3f);
        assertEquals(floorDepth, depth(SIZE / 2, SIZE / 2), 0f);
        // Half faded: a screen door, some pixels water and some floor.
        drawScene(-3f);
        drawWater(frame(), 0.5f);
        int waterPixels = 0;
        for (int px = 0; px < 8; px++) {
            for (int py = 0; py < 8; py++) {
                if (Math.abs(pixel(24 + px, 24 + py)[0] - FLOOR[0]) > 0.02f) waterPixels++;
            }
        }
        assertEquals(32, waterPixels, "half of an 8x8 block of pixels");
    }

    private static int[] state() {
        int[] s = new int[20];
        int i = 0;
        s[i++] = glIsEnabled(GL_DEPTH_TEST) ? 1 : 0;
        s[i++] = glIsEnabled(GL_CULL_FACE) ? 1 : 0;
        s[i++] = glIsEnabled(GL_BLEND) ? 1 : 0;
        s[i++] = glIsEnabled(GL_POLYGON_OFFSET_FILL) ? 1 : 0;
        s[i++] = glGetBoolean(GL_DEPTH_WRITEMASK) ? 1 : 0;
        s[i++] = glGetInteger(GL_DEPTH_FUNC);
        s[i++] = Float.floatToIntBits(glGetFloat(GL_POLYGON_OFFSET_FACTOR));
        s[i++] = Float.floatToIntBits(glGetFloat(GL_POLYGON_OFFSET_UNITS));
        ByteBuffer mask = org.lwjgl.BufferUtils.createByteBuffer(4);
        glGetBooleanv(GL_COLOR_WRITEMASK, mask);
        s[i++] = mask.get(0) | mask.get(1) << 1 | mask.get(2) << 2 | mask.get(3) << 3;
        s[i++] = glGetInteger(GL_CURRENT_PROGRAM);
        s[i++] = glGetInteger(GL_ACTIVE_TEXTURE);
        s[i++] = glGetInteger(GL_DRAW_FRAMEBUFFER_BINDING);
        s[i++] = glGetInteger(GL_READ_FRAMEBUFFER_BINDING);
        int active = glGetInteger(GL_ACTIVE_TEXTURE);
        glActiveTexture(GL_TEXTURE9);
        s[i++] = glGetInteger(GL_TEXTURE_BINDING_2D);
        glActiveTexture(GL_TEXTURE10);
        s[i++] = glGetInteger(GL_TEXTURE_BINDING_2D);
        glActiveTexture(active);
        s[i++] = glGetInteger(GL_BLEND_SRC_RGB);
        s[i++] = glGetInteger(GL_BLEND_DST_RGB);
        int[] viewport = new int[4];
        glGetIntegerv(GL_VIEWPORT, viewport);
        s[i++] = viewport[2];
        s[i++] = viewport[3];
        s[i] = glGetInteger(GL_VERTEX_ARRAY_BINDING);
        return s;
    }

    @Test
    void thePassRestoresTheGlStateItChanges() {
        view.setLookAt(0f, 6f, 0f, 0f, 0f, 0f, 0f, 0f, -1f);
        water.settings(plainWater());
        drawScene(-3f);
        int tex9 = glGenTextures(), tex10 = glGenTextures();
        // A state unlike the pass's own on every count.
        glDisable(GL_DEPTH_TEST);
        glDepthFunc(GL_GREATER);
        glDepthMask(false);
        glEnable(GL_CULL_FACE);
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_ONE);
        glDisable(GL_POLYGON_OFFSET_FILL);
        glPolygonOffset(2f, 3f);
        glColorMask(true, false, true, false);
        glUseProgram(flatProgram.getProgramId());
        glActiveTexture(GL_TEXTURE9);
        glBindTexture(GL_TEXTURE_2D, tex9);
        glActiveTexture(GL_TEXTURE10);
        glBindTexture(GL_TEXTURE_2D, tex10);
        glActiveTexture(GL_TEXTURE3);
        int[] before = state();
        WaterFrame f = frame();
        water.begin(waterProgram.getProgramId(), f);
        assertEquals(waterProgram.getProgramId(), glGetInteger(GL_CURRENT_PROGRAM), "the program is current");
        assertTrue(glIsEnabled(GL_DEPTH_TEST));
        assertTrue(!glIsEnabled(GL_BLEND), "the surface is shaded opaque");
        assertThrows(IllegalStateException.class, () -> water.begin(waterProgram.getProgramId(), f),
            "a pass cannot begin twice");
        water.colorStage();
        water.end();
        nativePasses.assertRan();
        assertArrayEquals(before, state());
        assertThrows(IllegalStateException.class, water::end, "no pass begun");
        assertEquals(GL_NO_ERROR, glGetError());
        glColorMask(true, true, true, true);
        glDepthMask(true);
        glUseProgram(0);
        glDeleteTextures(tex9);
        glDeleteTextures(tex10);
    }

    @Test
    void settingsOutOfRangeAreRefused() {
        WaterSettings s = CendaRender.waterDefaults();
        water.settings(s);
        assertEquals(s.ssrSteps, water.settings().ssrSteps);
        s.ior = 0.5f;
        assertThrows(IllegalStateException.class, () -> water.settings(s));
        s.ior = 1.333f;
        s.ssrSteps = 65;
        assertThrows(IllegalStateException.class, () -> water.settings(s));
        s.ssrSteps = 8;
        s.patternPeriod = 0f;
        assertThrows(IllegalStateException.class, () -> water.settings(s));
        assertEquals(24, water.settings().ssrSteps, "a refused struct changes nothing");
        WaterFrame f = frame();
        f.sceneColorUnit = f.sceneDepthUnit;
        assertThrows(IllegalStateException.class, () -> water.begin(waterProgram.getProgramId(), f));
    }
}
