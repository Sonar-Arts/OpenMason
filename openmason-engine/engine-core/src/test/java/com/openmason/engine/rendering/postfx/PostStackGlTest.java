package com.openmason.engine.rendering.postfx;

import com.openmason.engine.testing.GlWindow;
import com.openmason.engine.rendering.CendaRender;
import com.openmason.engine.rendering.gl.NativePassCheck;
import com.openmason.engine.rendering.shaders.ShaderProgram;
import com.openmason.engine.rendering.shaders.ShaderResourceLoader;
import org.joml.Matrix4f;
import org.junit.jupiter.api.AfterEach;
import org.junit.jupiter.api.BeforeEach;
import org.junit.jupiter.api.Test;
import org.lwjgl.BufferUtils;

import java.nio.ByteBuffer;
import java.nio.FloatBuffer;

import static org.junit.jupiter.api.Assertions.assertArrayEquals;
import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertNotEquals;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;
import static org.lwjgl.opengl.GL33.*;

/**
 * The post stack (#127) on a real context: with its defaults the final pass is the old tone map pixel for pixel;
 * bloom spreads a bright light's glow; AgX's inverse undoes it; grading with identity values (and an identity LUT)
 * changes nothing visible; FXAA and SMAA (every preset) soften a hard edge; TAA's jitter is sub-pixel and centred,
 * its history converges on an antialiased edge and leaves no ghost when the scene changes, and a first-person layer
 * keeps its history on screen when the camera turns; ambient occlusion darkens a corner and touches only captured
 * ambient light, never a pixel whose tag a later draw broke, and restores the GL state round it. Needs a display:
 * opt in with {@code -Dopenmason.postfx.gl=true}.
 */
class PostStackGlTest {

    private static final String SCENE_VERT = """
        #version 330 core
        layout(location = 0) in vec3 aPos;
        uniform mat4 projection;
        void main() { gl_Position = projection * vec4(aPos, 1.0); }
        """;
    private static final String SCENE_FRAG_HEAD = """
        #version 330 core
        layout(location = 0) out vec4 fragColor;
        """;
    private static final String SCENE_FRAG_TAIL = """
        uniform vec3 colour;
        uniform vec3 ambient;
        void main() {
            fragColor = vec4(colour, 1.0);
            masonWriteAmbient(ambient);
        }
        """;
    private static final String PLAIN_FRAG = """
        #version 330 core
        layout(location = 0) out vec4 fragColor;
        uniform vec3 colour;
        void main() { fragColor = vec4(colour, 1.0); }
        """;

    private GlWindow window;
    private NativePassCheck nativePasses;
    private CendaRender.Post post;
    private final java.util.List<Runnable> cleanup = new java.util.ArrayList<>();

    @BeforeEach
    void createContext() {
        assumeTrue(Boolean.getBoolean("openmason.postfx.gl"), "opt in with -Dopenmason.postfx.gl=true");
        assumeTrue(CendaRender.isAvailable(), () -> "Cenda render unavailable: " + CendaRender.unavailableReason());
        window = GlWindow.open(16, 16);
        nativePasses = NativePassCheck.start();
        post = CendaRender.createPost();
    }

    @AfterEach
    void destroyContext() {
        if (window == null) return;
        for (int i = cleanup.size() - 1; i >= 0; i--) cleanup.get(i).run();
        if (post != null) post.close();
        nativePasses.stop();
        window.close();
        window = null;
        nativePasses.assertClean();
    }

    // ---------------------------------------------------------------------------------------------

    @Test
    void withItsDefaultsTheStackIsTheOldToneMap() {
        final int w = 64, h = 32;
        int scene = sceneTexture(w, h, (x, y) -> {
            float v = (float) Math.pow(x / (float) (w - 1), 3) * 6f;
            return new float[] {v * (0.2f + 0.8f * (y % 4) / 3f), v * (0.3f + 0.7f * ((y / 4) % 4) / 3f),
                v * (1f - y / (float) h)};
        });
        int oldTarget = ldrTarget(w, h);
        int newTarget = ldrTarget(w, h);
        try (CendaRender.ToneMap toneMap = CendaRender.createToneMap()) {
            for (float[] grade : new float[][] {{0.82f, 0f}, {1.7f, 0.6f}}) {
                bind(oldTarget, w, h);
                toneMap.draw(scene, grade[0], grade[1]);
                bind(newTarget, w, h);
                glEnable(GL_DEPTH_TEST);
                glEnable(GL_BLEND);
                post.finish(scene, w, h, grade[0], grade[1]);
                assertTrue(!glIsEnabled(GL_DEPTH_TEST) && !glIsEnabled(GL_BLEND), "depth test and blending off");
                assertEquals(0, glGetInteger(GL_CURRENT_PROGRAM), "no program");
                assertEquals(GL_TEXTURE0, glGetInteger(GL_ACTIVE_TEXTURE), "unit 0 active");
                assertEquals(0, glGetInteger(GL_TEXTURE_BINDING_2D), "no texture on unit 0");
                assertEquals(fbo(newTarget), glGetInteger(GL_DRAW_FRAMEBUFFER_BINDING), "the host's framebuffer");
                assertArrayEquals(readRgba8(oldTarget, w, h), readRgba8(newTarget, w, h),
                    "exposure " + grade[0] + ", night " + grade[1]);
            }
        }
        assertEquals(GL_NO_ERROR, glGetError());
    }

    @Test
    void bloomSpreadsABrightLightsGlow() {
        final int w = 64, h = 64;
        int scene = sceneTexture(w, h, (x, y) -> Math.abs(x - 32) < 2 && Math.abs(y - 32) < 2
            ? new float[] {8f, 7f, 6f} : new float[] {0f, 0f, 0f});
        int target = ldrTarget(w, h);
        bind(target, w, h);
        post.finish(scene, w, h, 1f, 0f);
        byte[] plain = readRgba8(target, w, h);
        PostFxSettings s = CendaRender.postDefaults();
        s.bloom = true;
        s.bloomIntensity = 0.5f;
        post.settings(s);
        bind(target, w, h);
        post.finish(scene, w, h, 1f, 0f);
        byte[] bloomed = readRgba8(target, w, h);
        assertTrue(red(plain, w, 40, 32) <= 2, "no glow without bloom");
        assertTrue(red(bloomed, w, 40, 32) > 6, "glow 8 pixels from the light: " + red(bloomed, w, 40, 32));
        assertTrue(red(bloomed, w, 40, 32) > red(bloomed, w, 56, 32), "the glow falls off");
        assertNotEquals(0, post.texture(CendaRender.Post.TEXTURE_BLOOM));
        assertEquals(GL_NO_ERROR, glGetError());
    }

    @Test
    void agxIsSelectableAndItsInverseUndoesIt() {
        final int w = 32, h = 8;
        int scene = sceneTexture(w, h, (x, y) -> {
            float v = x / (float) (w - 1) * 2f;
            return new float[] {v, v * 0.8f, v * 0.5f};
        });
        int aces = ldrTarget(w, h);
        int agx = ldrTarget(w, h);
        bind(aces, w, h);
        post.finish(scene, w, h, 1f, 0f);
        PostFxSettings s = CendaRender.postDefaults();
        s.tonemapper = PostFxSettings.TONEMAPPER_AGX;
        post.settings(s);
        bind(agx, w, h);
        post.finish(scene, w, h, 1f, 0f);
        byte[] a = readRgba8(aces, w, h);
        byte[] b = readRgba8(agx, w, h);
        int differing = 0;
        for (int i = 0; i < a.length; i++) if (Math.abs((a[i] & 0xff) - (b[i] & 0xff)) > 2) differing++;
        assertTrue(differing > a.length / 8, "AgX draws another curve (" + differing + " bytes differ)");

        // displayToScene(sceneToDisplay(x)) = x for AgX, where its log window does not clip.
        ShaderProgram probe = program(ShaderResourceLoader.load("/shaders/postfx/fullscreen.vert"),
            "#version 330 core\nin vec2 vUv;\nout vec4 fragColor;\n"
                + ShaderResourceLoader.load("/shaders/postfx/tone_curve.glsl")
                + "\nvoid main() {\n"
                + "    vec3 scene = vec3(0.02, 0.1, 0.3) + vUv.x * vec3(1.5, 1.2, 1.0);\n"
                + "    vec3 shown = sceneToDisplay(scene, 1.3, TONE_MAPPER_AGX);\n"
                + "    vec3 back = displayToScene(shown, 1.3, TONE_MAPPER_AGX);\n"
                + "    fragColor = vec4(abs(back - scene) / scene, 1.0);\n"
                + "}\n");
        int floats = floatTarget(64, 1);
        bind(floats, 64, 1);
        probe.bind();
        FullscreenQuad quad = new FullscreenQuad();
        quad.draw();
        quad.cleanup();
        float[] error = readFloats(floats, 64, 1);
        for (int i = 0; i < 64; i++) {
            for (int c = 0; c < 3; c++) {
                assertTrue(error[i * 4 + c] < 2e-3f, "AgX round trip error " + error[i * 4 + c] + " at " + i);
            }
        }
        assertEquals(GL_NO_ERROR, glGetError());
    }

    @Test
    void anIdentityGradeChangesNothingVisible() {
        final int w = 32, h = 32;
        int scene = sceneTexture(w, h, (x, y) -> new float[] {x / 31f * 1.5f, y / 31f * 1.2f, (x + y) / 62f});
        int off = ldrTarget(w, h);
        int on = ldrTarget(w, h);
        bind(off, w, h);
        post.finish(scene, w, h, 1f, 0f);
        PostFxSettings s = CendaRender.postDefaults();
        s.grade = true;
        post.settings(s);
        bind(on, w, h);
        post.finish(scene, w, h, 1f, 0f);
        assertClose(readRgba8(off, w, h), readRgba8(on, w, h), 1, "identity lift/gamma/gain");

        int n = 17;
        byte[] lut = new byte[n * n * n * 4];
        for (int b = 0; b < n; b++) {
            for (int g = 0; g < n; g++) {
                for (int r = 0; r < n; r++) {
                    int i = ((b * n + g) * n + r) * 4;
                    lut[i] = (byte) Math.round(r * 255f / (n - 1));
                    lut[i + 1] = (byte) Math.round(g * 255f / (n - 1));
                    lut[i + 2] = (byte) Math.round(b * 255f / (n - 1));
                    lut[i + 3] = (byte) 255;
                }
            }
        }
        post.lut(lut, n);
        bind(on, w, h);
        post.finish(scene, w, h, 1f, 0f);
        assertClose(readRgba8(off, w, h), readRgba8(on, w, h), 2, "identity LUT");

        // An inverting LUT inverts.
        for (int i = 0; i < lut.length; i += 4) {
            for (int c = 0; c < 3; c++) lut[i + c] = (byte) (255 - (lut[i + c] & 0xff));
        }
        post.lut(lut, n);
        bind(on, w, h);
        post.finish(scene, w, h, 1f, 0f);
        byte[] plain = readRgba8(off, w, h);
        byte[] inverted = readRgba8(on, w, h);
        int i = (16 * w + 16) * 4;
        assertTrue(Math.abs((plain[i] & 0xff) + (inverted[i] & 0xff) - 255) <= 3, "the LUT inverts red");
        post.lut(null, 0);
        assertEquals(GL_NO_ERROR, glGetError());
    }

    @Test
    void fxaaSoftensAHardEdge() {
        final int w = 64, h = 64;
        int scene = sceneTexture(w, h, (x, y) -> x * 3 > y * 2 + 10 ? new float[] {1.5f, 1.5f, 1.5f}
            : new float[] {0.02f, 0.02f, 0.02f});
        int plain = ldrTarget(w, h);
        int smooth = ldrTarget(w, h);
        bind(plain, w, h);
        post.finish(scene, w, h, 1f, 0f);
        PostFxSettings s = CendaRender.postDefaults();
        s.aa = PostFxSettings.AA_FXAA;
        s.aaQuality = 2;
        post.settings(s);
        bind(smooth, w, h);
        glViewport(0, 0, w, h);
        post.finish(scene, w, h, 1f, 0f);
        assertEquals(fbo(smooth), glGetInteger(GL_DRAW_FRAMEBUFFER_BINDING), "the host's framebuffer");
        int[] viewport = new int[4];
        glGetIntegerv(GL_VIEWPORT, viewport);
        assertArrayEquals(new int[] {0, 0, w, h}, viewport, "the host's viewport");
        int before = midTones(readRgba8(plain, w, h));
        int after = midTones(readRgba8(smooth, w, h));
        assertTrue(after > before + 20, "FXAA blends the edge: " + before + " -> " + after + " mid-tone pixels");
        // Flat areas stay as they were.
        byte[] a = readRgba8(plain, w, h);
        byte[] b = readRgba8(smooth, w, h);
        int corner = (60 * w + 4) * 4;
        assertTrue(Math.abs((a[corner] & 0xff) - (b[corner] & 0xff)) <= 1, "flat dark area unchanged");
        assertEquals(GL_NO_ERROR, glGetError());
    }

    @Test
    void smaaSmoothsAHardEdgeAtEveryPreset() {
        final int w = 64, h = 64;
        int scene = sceneTexture(w, h, (x, y) -> x * 3 > y * 2 + 10 ? new float[] {1.5f, 1.5f, 1.5f}
            : new float[] {0.02f, 0.02f, 0.02f});
        int plain = ldrTarget(w, h);
        bind(plain, w, h);
        post.finish(scene, w, h, 1f, 0f);
        byte[] a = readRgba8(plain, w, h);
        int before = midTones(a);
        for (int quality = 0; quality <= 2; quality++) {
            int smooth = ldrTarget(w, h);
            PostFxSettings s = CendaRender.postDefaults();
            s.aa = PostFxSettings.AA_SMAA;
            s.aaQuality = quality;
            post.settings(s);
            bind(smooth, w, h);
            post.finish(scene, w, h, 1f, 0f);
            assertEquals(fbo(smooth), glGetInteger(GL_DRAW_FRAMEBUFFER_BINDING), "the host's framebuffer");
            int[] viewport = new int[4];
            glGetIntegerv(GL_VIEWPORT, viewport);
            assertArrayEquals(new int[] {0, 0, w, h}, viewport, "the host's viewport");
            byte[] b = readRgba8(smooth, w, h);
            int after = midTones(b);
            assertTrue(after > before + 20, "SMAA (quality " + quality + ") blends the edge: " + before + " -> "
                + after + " mid-tone pixels");
            int corner = (60 * w + 4) * 4;
            assertTrue(Math.abs((a[corner] & 0xff) - (b[corner] & 0xff)) <= 1, "flat dark area unchanged");
            assertTrue(post.texture(CendaRender.Post.TEXTURE_SMAA_EDGES) != 0, "edges target");
        }
        assertEquals(GL_NO_ERROR, glGetError());
    }

    @Test
    void taaJitterIsSubPixelAndCentred() {
        float[] j = new float[2];
        post.jitter(100, 50, j);
        assertArrayEquals(new float[] {0f, 0f}, j, "no jitter while TAA is off");
        PostFxSettings s = CendaRender.postDefaults();
        s.aa = PostFxSettings.AA_TAA;
        post.settings(s);
        int scene = sceneTexture(4, 4, (x, y) -> new float[] {0.5f, 0.5f, 0.5f});
        int out = ldrTarget(4, 4);
        double sx = 0, sy = 0;
        java.util.Set<String> seen = new java.util.HashSet<>();
        for (int i = 0; i < 8; i++) {
            post.jitter(100, 50, j);
            assertTrue(Math.abs(j[0]) <= 1f / 100 && Math.abs(j[1]) <= 1f / 50, "within half a pixel: " + j[0] + ", " + j[1]);
            seen.add(j[0] + "," + j[1]);
            sx += j[0] * 50;   // in pixels
            sy += j[1] * 25;
            bind(out, 4, 4);
            post.finish(scene, 4, 4, 1f, 0f);  // advances the sequence
        }
        assertEquals(8, seen.size(), "eight distinct offsets");
        assertTrue(Math.abs(sx / 8) < 0.1 && Math.abs(sy / 8) < 0.1, "centred: " + sx / 8 + ", " + sy / 8);
        assertEquals(GL_NO_ERROR, glGetError());
    }

    @Test
    void taaConvergesOnAnAntialiasedEdgeAndDoesNotGhost() {
        final int w = 64, h = 64;
        int depth = depthTexture(w, h, 0.5f);
        PostFxSettings s = CendaRender.postDefaults();
        s.aa = PostFxSettings.AA_TAA;
        s.aaQuality = 1;
        post.settings(s);
        float[] identity = new Matrix4f().get(new float[16]);
        float[] projection = new Matrix4f().perspective((float) Math.toRadians(70), 1f, 0.1f, 100f).get(new float[16]);
        // A hard sloped edge, rendered jittered: a pixel centre c shows the scene at c - jitter.
        // The same edge without anti-aliasing: a staircase.
        PostFxSettings off = CendaRender.postDefaults();
        post.settings(off);
        int hard = sceneTexture(w, h, (x, y) -> (x + 0.5f) * 3 > (y + 0.5f) * 2 + 10.25f
            ? new float[] {1.5f, 1.5f, 1.5f} : new float[] {0.02f, 0.02f, 0.02f});
        int plain = ldrTarget(w, h);
        bind(plain, w, h);
        post.finish(hard, w, h, 1f, 0f);
        int before = midTones(readRgba8(plain, w, h));
        post.settings(s);
        int out = ldrTarget(w, h);
        float[] j = new float[2];
        for (int frame = 0; frame < 24; frame++) {
            post.jitter(w, h, j);
            float jx = j[0] * w / 2f, jy = j[1] * h / 2f;
            int scene = sceneTexture(w, h, (x, y) -> (x + 0.5f - jx) * 3 > (y + 0.5f - jy) * 2 + 10.25f
                ? new float[] {1.5f, 1.5f, 1.5f} : new float[] {0.02f, 0.02f, 0.02f});
            bind(out, w, h);
            post.finish(scene, w, h, 1f, 0f, depth, identity, projection, frame == 0);
        }
        byte[] converged = readRgba8(out, w, h);
        int after = midTones(converged);
        assertTrue(after > before + 20, "TAA resolves the edge: " + before + " -> " + after + " mid-tone pixels");
        assertTrue(post.texture(CendaRender.Post.TEXTURE_TAA) != 0, "history");
        // The scene changes completely (a cut the host did not report): the history is clipped to the new
        // neighbourhood, so no trace of the old frame survives on a flat area.
        int black = sceneTexture(w, h, (x, y) -> new float[] {0f, 0f, 0f});
        bind(out, w, h);
        post.finish(black, w, h, 1f, 0f, depth, identity, projection, false);
        byte[] after2 = readRgba8(out, w, h);
        int brightest = 0;
        for (int i = 0; i < after2.length; i += 4) brightest = Math.max(brightest, after2[i] & 0xff);
        assertTrue(brightest <= 2, "no ghost of the old frame: " + brightest);
        assertEquals(GL_NO_ERROR, glGetError());
    }

    @Test
    void taaKeepsAFirstPersonLayersHistoryOnScreen() {
        final int w = 32, h = 32;
        Matrix4f perspective = new Matrix4f().perspective((float) Math.toRadians(70), 1f, 0.1f, 100f);
        float[] projection = perspective.get(new float[16]);
        // Depths at view distance 0.12 (a first-person slab) and 50 (the world).
        int near = depthTexture(w, h, depthAt(perspective, 0.12f));
        int far = depthTexture(w, h, depthAt(perspective, 50f));
        // The camera turned so far that every world pixel's history is off screen.
        float[] turned = new Matrix4f().translation(3f, 0f, 0f).get(new float[16]);
        int grey = sceneTexture(w, h, (x, y) -> new float[] {0.75f, 0.75f, 0.75f});
        int stripes = sceneTexture(w, h, (x, y) -> (x / 2) % 2 == 0 ? new float[] {1.5f, 1.5f, 1.5f}
            : new float[] {0.02f, 0.02f, 0.02f});
        float[][] results = new float[2][];
        int[] depths = {near, far};
        for (int i = 0; i < 2; i++) {
            PostFxSettings s = CendaRender.postDefaults();
            s.aa = PostFxSettings.AA_TAA;
            s.aaQuality = 0;
            s.taaNear = 0.2f;
            post.settings(s);
            int out = floatTarget(w, h);
            bind(out, w, h);
            post.finish(grey, w, h, 1f, 0f, depths[i], turned, projection, true);
            post.finish(stripes, w, h, 1f, 0f, depths[i], turned, projection, false);
            results[i] = readFloats(out, w, h);
        }
        double difference = 0;
        for (int i = 0; i < results[0].length; i += 4) difference += Math.abs(results[0][i] - results[1][i]);
        difference /= w * h;
        assertTrue(difference > 0.1, "the near layer keeps its on-screen history, the world's is off screen: "
            + difference);
        assertEquals(GL_NO_ERROR, glGetError());
    }

    /** The depth-buffer value of a point {@code distance} in front of a camera with {@code projection}. */
    private static float depthAt(Matrix4f projection, float distance) {
        org.joml.Vector4f clip = projection.transform(new org.joml.Vector4f(0f, 0f, -distance, 1f));
        return clip.z / clip.w * 0.5f + 0.5f;
    }

    @Test
    void ambientOcclusionDarkensACornerAndOnlyCapturedAmbient() {
        final int w = 64, h = 64;
        Matrix4f projection = new Matrix4f().perspective((float) Math.toRadians(70), 1f, 0.1f, 100f);
        HdrScene scene = hdrScene(w, h);
        int color = scene.color(), depth = scene.depth(), fbo = scene.fbo();

        PostFxSettings s = CendaRender.postDefaults();
        s.ao = true;
        s.aoQuality = 2;
        s.aoStrength = 1f;
        s.aoPower = 1f;
        post.settings(s);
        post.ambientAttach(fbo, w, h);

        // Seen from 2 blocks up, looking 35 degrees down: a floor (y = 0) running into a wall (z = -5),
        // and a pillar a later draw puts in front without writing location 1 (its pixels keep their colour).
        Matrix4f view = new Matrix4f().rotateX((float) Math.toRadians(35)).translate(0, -2, 0);
        Matrix4f viewProjection = new Matrix4f(projection).mul(view);
        float[] floor = {-4, 0, 0, 4, 0, 0, 4, 0, -5, -4, 0, 0, 4, 0, -5, -4, 0, -5};
        float[] wall = {-4, 0, -5, 4, 0, -5, 4, 5, -5, -4, 0, -5, 4, 5, -5, -4, 5, -5};
        float[] post2 = {1.5f, 0, -3, 2f, 0, -3, 2f, 3, -3, 1.5f, 0, -3, 2f, 3, -3, 1.5f, 3, -3};
        ShaderProgram capture = program(SCENE_VERT, SCENE_FRAG_HEAD
            + ShaderResourceLoader.load("/shaders/postfx/ambient_out.glsl") + SCENE_FRAG_TAIL);
        ShaderProgram plain = program(SCENE_VERT, PLAIN_FRAG);
        for (String name : new String[] {"projection", "colour", "ambient"}) capture.createUniform(name);
        for (String name : new String[] {"projection", "colour"}) plain.createUniform(name);
        int vao = glGenVertexArrays();
        int vbo = glGenBuffers();
        cleanup.add(() -> {
            glDeleteBuffers(vbo);
            glDeleteVertexArrays(vao);
        });

        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glViewport(0, 0, w, h);
        glClearColor(0f, 0f, 0f, 0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        post.beginFrame(fbo);
        glEnable(GL_DEPTH_TEST);
        post.ambientCapture(fbo, true);
        capture.bind();
        capture.setUniform("projection", viewProjection);
        capture.setUniform("colour", new org.joml.Vector3f(0.6f));
        capture.setUniform("ambient", new org.joml.Vector3f(0.4f));
        draw(vao, vbo, floor);
        draw(vao, vbo, wall);
        post.ambientCapture(fbo, false);
        plain.bind();
        plain.setUniform("projection", viewProjection);
        plain.setUniform("colour", new org.joml.Vector3f(0.6f));
        draw(vao, vbo, post2);
        float[] before = readFloats(fbo, w, h);

        // A host state the pass must give back.
        glEnable(GL_BLEND);
        glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ZERO);
        glBlendEquation(GL_FUNC_ADD);
        glActiveTexture(GL_TEXTURE3);
        glViewport(1, 2, 30, 40);
        int program = plain.getProgramId();
        post.ambientOcclusion(color, depth, w, h, projection.get(new float[16]), 0);
        assertTrue(glIsEnabled(GL_BLEND) && glIsEnabled(GL_DEPTH_TEST), "blend and depth test as left");
        assertEquals(GL_SRC_ALPHA, glGetInteger(GL_BLEND_SRC_RGB));
        assertEquals(GL_ONE_MINUS_SRC_ALPHA, glGetInteger(GL_BLEND_DST_RGB));
        assertEquals(GL_FUNC_ADD, glGetInteger(GL_BLEND_EQUATION_RGB));
        assertEquals(GL_TEXTURE3, glGetInteger(GL_ACTIVE_TEXTURE));
        assertEquals(program, glGetInteger(GL_CURRENT_PROGRAM));
        assertEquals(fbo, glGetInteger(GL_DRAW_FRAMEBUFFER_BINDING));
        int[] viewport = new int[4];
        glGetIntegerv(GL_VIEWPORT, viewport);
        assertArrayEquals(new int[] {1, 2, 30, 40}, viewport);
        glDisable(GL_BLEND);
        glDisable(GL_DEPTH_TEST);
        glActiveTexture(GL_TEXTURE0);
        float[] after = readFloats(fbo, w, h);

        int[] corner = pixel(viewProjection, 0, 0.02f, -4.85f, w, h);
        int[] openFloor = pixel(viewProjection, 0, 0, -2.2f, w, h);
        int[] openWall = pixel(viewProjection, -1.5f, 1.6f, -5, w, h);
        int[] pillar = pixel(viewProjection, 1.75f, 1.0f, -3, w, h);
        float cornerLoss = 0f;
        for (int dy = -2; dy <= 2; dy++) cornerLoss = Math.max(cornerLoss, loss(before, after, w, corner[0], corner[1] + dy));
        float openFloorLoss = loss(before, after, w, openFloor[0], openFloor[1]);
        float openWallLoss = loss(before, after, w, openWall[0], openWall[1]);
        assertTrue(cornerLoss > 0.04f, "the corner loses ambient light: " + cornerLoss);
        assertTrue(cornerLoss > openFloorLoss + 0.03f && cornerLoss > openWallLoss + 0.03f,
            "more than open ground: corner " + cornerLoss + ", floor " + openFloorLoss + ", wall " + openWallLoss);
        assertTrue(cornerLoss <= 0.4f + 1e-3f, "never more than the ambient captured: " + cornerLoss);
        assertEquals(0f, loss(before, after, w, pillar[0], pillar[1]), 1e-4f, "the pillar drawn without capture keeps its colour");
        assertNotEquals(0, post.texture(CendaRender.Post.TEXTURE_AO));
        assertEquals(GL_NO_ERROR, glGetError());
    }

    /** Level ground has nothing to occlude it: a rounding error of the averages once darkened whole pixel rows. */
    @Test
    void ambientOcclusionLeavesOpenGroundExactlyAsItWas() {
        final int w = 320, h = 240;
        Matrix4f projection = new Matrix4f().perspective((float) Math.toRadians(70), (float) w / h, 0.1f, 100f);
        HdrScene scene = hdrScene(w, h);
        PostFxSettings s = CendaRender.postDefaults();
        s.ao = true;
        s.aoStrength = 1f;
        s.aoPower = 1.5f;
        post.settings(s);
        post.ambientAttach(scene.fbo(), w, h);
        ShaderProgram capture = program(SCENE_VERT, SCENE_FRAG_HEAD
            + ShaderResourceLoader.load("/shaders/postfx/ambient_out.glsl") + SCENE_FRAG_TAIL);
        for (String name : new String[] {"projection", "colour", "ambient"}) capture.createUniform(name);
        int vao = glGenVertexArrays();
        int vbo = glGenBuffers();
        cleanup.add(() -> {
            glDeleteBuffers(vbo);
            glDeleteVertexArrays(vao);
        });
        float[] ground = {-40, 0, 40, 40, 0, 40, 40, 0, -40, -40, 0, 40, 40, 0, -40, -40, 0, -40};
        for (int pitch = 50; pitch <= 80; pitch += 10) {
            glBindFramebuffer(GL_FRAMEBUFFER, scene.fbo());
            glViewport(0, 0, w, h);
            glClearColor(0f, 0f, 0f, 0f);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
            post.beginFrame(scene.fbo());
            glEnable(GL_DEPTH_TEST);
            post.ambientCapture(scene.fbo(), true);
            capture.bind();
            capture.setUniform("projection", new Matrix4f(projection)
                .mul(new Matrix4f().rotateX((float) Math.toRadians(pitch)).translate(0, -1.63f, 0)));
            capture.setUniform("colour", new org.joml.Vector3f(0.6f, 0.5f, 0.3f));
            capture.setUniform("ambient", new org.joml.Vector3f(0.55f, 0.48f, 0.29f)); // low sun: nearly all of it is ambient
            draw(vao, vbo, ground);
            post.ambientCapture(scene.fbo(), false);
            glDisable(GL_DEPTH_TEST);
            float[] before = readFloats(scene.fbo(), w, h);
            assertTrue(before[(h / 2 * w + w / 2) * 4] > 0.5f, "the ground is in view");
            post.ambientOcclusion(scene.color(), scene.depth(), w, h, projection.get(new float[16]), 0);
            assertArrayEquals(before, readFloats(scene.fbo(), w, h), "looking " + pitch + " degrees down");
        }
        assertEquals(GL_NO_ERROR, glGetError());
    }

    @Test
    void withoutAmbientOcclusionCaptureWritesNothing() {
        final int w = 16, h = 16;
        int fbo = glGenFramebuffers();
        int color = glGenTextures();
        glBindTexture(GL_TEXTURE_2D, color);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_R11F_G11F_B10F, w, h, 0, GL_RGB, GL_FLOAT, (FloatBuffer) null);
        filters(GL_LINEAR);
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, color, 0);
        cleanup.add(() -> {
            glDeleteFramebuffers(fbo);
            glDeleteTextures(color);
        });
        post.ambientAttach(fbo, w, h);
        post.beginFrame(fbo);
        post.ambientCapture(fbo, true);
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        assertEquals(GL_NONE, glGetInteger(GL_DRAW_BUFFER1), "AO off: location 1 is no draw buffer");
        assertEquals(0, post.texture(CendaRender.Post.TEXTURE_AMBIENT), "nothing allocated while AO is off");
        assertEquals(GL_NO_ERROR, glGetError());
    }

    /** The chain through {@link PostProcessingPipeline}: a scene with the sun in it reaches the screen, resized or not. */
    @Test
    void theChainDrawsASceneToTheScreen() {
        PostProcessingPipeline chain = new PostProcessingPipeline(8, 8);
        cleanup.add(chain::cleanup);
        chain.resize(16, 16);
        PostFxSettings s = chain.settings();
        s.aa = PostFxSettings.AA_TAA;
        s.ao = true;
        chain.setSettings(s);
        assertTrue(chain.isAmbientOcclusionActive());
        Matrix4f projection = new Matrix4f().perspective((float) Math.toRadians(70), 1f, 0.1f, 100f), view = new Matrix4f();
        float[] jitter = chain.taaJitter(new float[2]);
        assertTrue(jitter[0] != 0f || jitter[1] != 0f);
        int[] pixels = new int[2];
        for (int i = 0; i < 2; i++) {
            glClearColor(0.2f, 0.2f, 0.2f, 1f);
            glDepthMask(true);
            chain.beginFrame();
            chain.beginAmbientCapture();
            chain.endAmbientCapture();
            chain.applyAmbientOcclusion(projection);
            chain.setTemporalCamera(projection, view, 0, 0, 0);
            chain.endFrame(new PostFxFrameParams(view, projection, new org.joml.Vector3f(0f, 0f, -1f),
                new org.joml.Vector3f(1f, 0.9f, 0.7f), i, 0, 1f, 0f));
            assertEquals(0, glGetInteger(GL_DRAW_FRAMEBUFFER_BINDING));
            assertTrue(glIsEnabled(GL_DEPTH_TEST) && !glIsEnabled(GL_BLEND));
            ByteBuffer pixel = BufferUtils.createByteBuffer(4);
            glReadPixels(8, 8, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
            pixels[i] = pixel.get(0) & 0xff;
            chain.resetHistory();
        }
        assertTrue(pixels[0] > 5 && pixels[1] > pixels[0] + 5, "the scene, then god rays over it: " + java.util.Arrays.toString(pixels));
        assertNotEquals(0, chain.debugTexture(CendaRender.Post.TEXTURE_TAA));
        assertEquals(GL_NO_ERROR, glGetError());
    }

    @Test
    void aTargetHasWhatItWasAskedFor() {
        RenderTarget target = new RenderTarget(7, 5, true, GL_RGBA16F);
        assertTrue(target.getColorTexture() != 0 && target.getDepthTexture() != 0);
        target.resize(9, 3);
        assertArrayEquals(new int[] {9, 3}, new int[] {target.getWidth(), target.getHeight()});
        target.bind();
        assertEquals(target.getFboId(), glGetInteger(GL_DRAW_FRAMEBUFFER_BINDING));
        target.cleanup();
        assertEquals(0, target.getFboId());
        assertEquals(GL_NO_ERROR, glGetError());
    }

    // ---------------------------------------------------------------------------------------------

    private interface Pixel {
        float[] at(int x, int y);
    }

    private int sceneTexture(int w, int h, Pixel pixel) {
        FloatBuffer data = BufferUtils.createFloatBuffer(w * h * 3);
        for (int y = 0; y < h; y++) {
            for (int x = 0; x < w; x++) data.put(pixel.at(x, y));
        }
        data.flip();
        int texture = glGenTextures();
        glBindTexture(GL_TEXTURE_2D, texture);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_R11F_G11F_B10F, w, h, 0, GL_RGB, GL_FLOAT, data);
        filters(GL_LINEAR);
        glBindTexture(GL_TEXTURE_2D, 0);
        cleanup.add(() -> glDeleteTextures(texture));
        return texture;
    }

    private record HdrScene(int color, int depth, int fbo) {}

    /** A scene target as the pipeline's: HDR colour + depth. */
    private HdrScene hdrScene(int w, int h) {
        int color = glGenTextures();
        glBindTexture(GL_TEXTURE_2D, color);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_R11F_G11F_B10F, w, h, 0, GL_RGB, GL_FLOAT, (FloatBuffer) null);
        filters(GL_LINEAR);
        int depth = glGenTextures();
        glBindTexture(GL_TEXTURE_2D, depth);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, w, h, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT,
            (ByteBuffer) null);
        filters(GL_NEAREST);
        int fbo = glGenFramebuffers();
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, color, 0);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, depth, 0);
        assertEquals(GL_FRAMEBUFFER_COMPLETE, glCheckFramebufferStatus(GL_FRAMEBUFFER));
        cleanup.add(() -> {
            glDeleteFramebuffers(fbo);
            glDeleteTextures(color);
            glDeleteTextures(depth);
        });
        return new HdrScene(color, depth, fbo);
    }

    /** A depth texture cleared to {@code value}. */
    private int depthTexture(int w, int h, float value) {
        int texture = glGenTextures();
        glBindTexture(GL_TEXTURE_2D, texture);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, w, h, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT,
            (ByteBuffer) null);
        filters(GL_NEAREST);
        int fbo = glGenFramebuffers();
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, texture, 0);
        glDrawBuffer(GL_NONE);
        glClearDepth(value);
        glClear(GL_DEPTH_BUFFER_BIT);
        glClearDepth(1.0);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        cleanup.add(() -> {
            glDeleteFramebuffers(fbo);
            glDeleteTextures(texture);
        });
        return texture;
    }

    /** An RGBA8 framebuffer; returns its texture (the framebuffer is {@link #fbo}). */
    private int ldrTarget(int w, int h) {
        return target(w, h, GL_RGBA8, GL_UNSIGNED_BYTE);
    }

    private int floatTarget(int w, int h) {
        return target(w, h, GL_RGBA32F, GL_FLOAT);
    }

    private final java.util.Map<Integer, Integer> fbos = new java.util.HashMap<>();

    private int target(int w, int h, int format, int type) {
        int texture = glGenTextures();
        glBindTexture(GL_TEXTURE_2D, texture);
        glTexImage2D(GL_TEXTURE_2D, 0, format, w, h, 0, GL_RGBA, type, (ByteBuffer) null);
        filters(GL_NEAREST);
        int fbo = glGenFramebuffers();
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
        assertEquals(GL_FRAMEBUFFER_COMPLETE, glCheckFramebufferStatus(GL_FRAMEBUFFER));
        fbos.put(texture, fbo);
        cleanup.add(() -> {
            glDeleteFramebuffers(fbo);
            glDeleteTextures(texture);
        });
        return texture;
    }

    private int fbo(int texture) {
        return fbos.get(texture);
    }

    private void bind(int texture, int w, int h) {
        glBindFramebuffer(GL_FRAMEBUFFER, fbo(texture));
        glViewport(0, 0, w, h);
    }

    private byte[] readRgba8(int texture, int w, int h) {
        glBindFramebuffer(GL_READ_FRAMEBUFFER, fbo(texture));
        ByteBuffer buffer = BufferUtils.createByteBuffer(w * h * 4);
        glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, buffer);
        byte[] out = new byte[w * h * 4];
        buffer.get(out);
        return out;
    }

    /** Reads framebuffer {@code fboOrTexture} (a target's texture, or a raw framebuffer name) as floats. */
    private float[] readFloats(int fboOrTexture, int w, int h) {
        glBindFramebuffer(GL_READ_FRAMEBUFFER, fbos.getOrDefault(fboOrTexture, fboOrTexture));
        FloatBuffer buffer = BufferUtils.createFloatBuffer(w * h * 4);
        glReadPixels(0, 0, w, h, GL_RGBA, GL_FLOAT, buffer);
        float[] out = new float[w * h * 4];
        buffer.get(out);
        return out;
    }

    private static void filters(int filter) {
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }

    private ShaderProgram program(String vert, String frag) {
        ShaderProgram p = new ShaderProgram();
        p.createVertexShader(vert);
        p.createFragmentShader(frag);
        p.link();
        cleanup.add(p::cleanup);
        return p;
    }

    private static void draw(int vao, int vbo, float[] triangles) {
        glBindVertexArray(vao);
        glBindBuffer(GL_ARRAY_BUFFER, vbo);
        glBufferData(GL_ARRAY_BUFFER, triangles, GL_STREAM_DRAW);
        glVertexAttribPointer(0, 3, GL_FLOAT, false, 12, 0L);
        glEnableVertexAttribArray(0);
        glDrawArrays(GL_TRIANGLES, 0, triangles.length / 3);
        glBindVertexArray(0);
    }

    /** The pixel world point (x, y, z) lands on. */
    private static int[] pixel(Matrix4f viewProjection, float x, float y, float z, int w, int h) {
        org.joml.Vector4f clip = viewProjection.transform(new org.joml.Vector4f(x, y, z, 1f));
        float nx = clip.x / clip.w, ny = clip.y / clip.w;
        return new int[] {(int) ((nx * 0.5f + 0.5f) * w), (int) ((ny * 0.5f + 0.5f) * h)};
    }

    private static int red(byte[] rgba, int w, int x, int y) {
        return rgba[(y * w + x) * 4] & 0xff;
    }

    private static float loss(float[] before, float[] after, int w, int x, int y) {
        int i = (y * w + x) * 4;
        return before[i] - after[i];
    }

    private static int midTones(byte[] rgba) {
        int n = 0;
        for (int i = 0; i < rgba.length; i += 4) {
            int v = rgba[i] & 0xff;
            if (v > 40 && v < 200) n++;
        }
        return n;
    }

    private static void assertClose(byte[] a, byte[] b, int tolerance, String what) {
        assertEquals(a.length, b.length);
        for (int i = 0; i < a.length; i++) {
            int d = Math.abs((a[i] & 0xff) - (b[i] & 0xff));
            assertTrue(d <= tolerance, what + ": byte " + i + " differs by " + d);
        }
    }
}
