package com.openmason.engine.rendering.volume;

import com.openmason.engine.testing.GlWindow;
import com.openmason.engine.rendering.CendaRender;
import com.openmason.engine.rendering.gl.NativePassCheck;
import com.openmason.engine.rendering.shaders.ShaderProgram;
import com.openmason.engine.rendering.shaders.ShaderResourceLoader;
import org.joml.Matrix4f;
import org.joml.Vector3f;
import org.junit.jupiter.api.AfterEach;
import org.junit.jupiter.api.BeforeEach;
import org.junit.jupiter.api.Test;

import java.nio.ByteBuffer;

import static org.junit.jupiter.api.Assertions.assertArrayEquals;
import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertNotEquals;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;
import static org.lwjgl.opengl.GL33.*;

/**
 * The native volumetrics pass ({@code cx_volume_*}, #112) on a real context, without any game: the engine's
 * sample medium (puffs on a lattice) over an empty scene and behind a wall. Proves the pass builds from the
 * spliced stages, bakes the light volume whole on its first frame and in shares after, that the volume holds a
 * puff's shadow under it and none in the gaps, the same for any render origin, that the medium is drawn over sky
 * and never over a nearer surface, and that every piece of GL state the pass touches (sampler objects included)
 * is back as the host left it. Needs a display: opt in with {@code -Dopenmason.volume.gl=true}.
 */
class VolumePassGlTest {

    private static final int SIZE = 96;
    private static final float SLAB_BOTTOM = 100f, SLAB_TOP = 164f;
    private static final float PUFF_SPACING = 256f;
    private static final int[] UNITS_2D = {11, 14, 19, 21, 22};
    private static final int[] UNITS_3D = {43, 44};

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
    /** Writes the light volume at one render-space point into every pixel. */
    private static final String PROBE_FRAG_HEAD = """
        #version 330 core
        out vec4 fragColor;
        uniform vec3 uProbe;
        """;
    private static final String PROBE_FRAG_TAIL = """
        void main() { fragColor = vec4(volLightDepth(uProbe), 1.0); }
        """;

    private GlWindow window;
    private NativePassCheck nativePasses;
    private int fbo, colorTexture, depthTexture, vao, vbo;
    private ShaderProgram flatProgram, probeProgram;
    private CendaRender.Volume volume;
    private final Matrix4f projection = new Matrix4f().perspective((float) Math.toRadians(70), 1f, 0.1f, 4000f);
    /** At the origin, looking up at 50 degrees along -Z: the slab fills the view. */
    private final Matrix4f view = new Matrix4f().rotateX((float) Math.toRadians(-50));

    @BeforeEach
    void createContext() {
        assumeTrue(Boolean.getBoolean("openmason.volume.gl"), "opt in with -Dopenmason.volume.gl=true");
        assumeTrue(CendaRender.isAvailable(), () -> "Cenda render unavailable: " + CendaRender.unavailableReason());
        window = GlWindow.open(16, 16);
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
        probeProgram = new ShaderProgram();
        probeProgram.createVertexShader(ShaderResourceLoader.load(VolumeSources.VERTEX));
        probeProgram.createFragmentShader(PROBE_FRAG_HEAD
            + ShaderResourceLoader.load("/shaders/volume/volume_light.glsl") + PROBE_FRAG_TAIL);
        probeProgram.link();

        volume = CendaRender.createVolume(VolumeSources.sample());
        setSampleUniforms();
    }

    /** The sample medium's own uniforms, on the march and on the light bake (the same module). */
    private void setSampleUniforms() {
        for (int program : new int[] {volume.marchProgram(0), volume.lightProgram()}) {
            ShaderProgram p = ShaderProgram.adopt(program);
            p.bind();
            p.setVec3("uVolSampleLight", new Vector3f(1.2f, 1.1f, 1.0f));
            p.setVec3("uVolSampleAmbient", new Vector3f(0.25f, 0.3f, 0.4f));
            p.setVec3("uVolSamplePuff", new Vector3f(PUFF_SPACING, 0.08f, 0.55f));
        }
        glUseProgram(0);
    }

    @AfterEach
    void destroyContext() {
        if (window == null) return;
        if (volume != null) volume.close();
        if (flatProgram != null) flatProgram.cleanup();
        if (probeProgram != null) probeProgram.cleanup();
        nativePasses.stop();
        window.close();
        window = null;
        nativePasses.assertClean();
    }

    /** Clears to black sky (depth 1) and, with {@code distance} finite, draws a grey wall across the view. */
    private void drawScene(float distance) {
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glViewport(0, 0, SIZE, SIZE);
        glDisable(GL_BLEND);
        glDisable(GL_CULL_FACE);
        glDisable(GL_SCISSOR_TEST);
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(GL_LESS);
        glDepthMask(true);
        glClearColor(0f, 0f, 0f, 1f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        if (!Float.isFinite(distance)) return;
        float r = 4000f;
        float[] v = {-r, -r, -distance, r, -r, -distance, r, r, -distance,
            -r, -r, -distance, r, r, -distance, -r, r, -distance};
        glBindBuffer(GL_ARRAY_BUFFER, vbo);
        glBufferData(GL_ARRAY_BUFFER, v, GL_DYNAMIC_DRAW);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        flatProgram.bind();
        flatProgram.setMat4("uProjection", projection);
        // The wall stands across the view axis, whatever the camera's pitch.
        flatProgram.setMat4("uView", new Matrix4f());
        flatProgram.setVec3("uColor", new Vector3f(0.5f));
        glBindVertexArray(vao);
        glDrawArrays(GL_TRIANGLES, 0, 6);
        glBindVertexArray(0);
        flatProgram.unbind();
    }

    private VolumeFrame frame() {
        VolumeFrame f = new VolumeFrame();
        f.projection.set(projection);
        f.view.set(view);
        f.camera.set(0f, 0f, 0f);
        f.slabBottom = SLAB_BOTTOM;
        f.slabTop = SLAB_TOP;
        f.fadeStart = 2500f;
        f.fadeEnd = 3000f;
        f.lightDirection[0].set(0f, 1f, 0f);
        System.arraycopy(UNITS_2D, 0, f.units2d, 0, 5);
        System.arraycopy(UNITS_3D, 0, f.units3d, 0, 2);
        return f;
    }

    private float[] readColor() {
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        float[] pixels = new float[SIZE * SIZE * 4];
        glReadPixels(0, 0, SIZE, SIZE, GL_RGBA, GL_FLOAT, pixels);
        return pixels;
    }

    /** The light volume at render-space {@code p}: optical depth toward light 0, the sky, light 1. */
    private float[] probe(float x, float y, float z) {
        return probe(x, y, z, 0, 0, 0);
    }

    /** The same for a render space whose origin is not the world's. */
    private float[] probe(float x, float y, float z, long originX, long originY, long originZ) {
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glViewport(0, 0, SIZE, SIZE);
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_BLEND);
        probeProgram.bind();
        probeProgram.setVec3("uProbe", new Vector3f(x, y, z));
        volume.bindLight(probeProgram.getProgramId(), UNITS_3D[0], originX, originY, originZ);
        glBindVertexArray(vao);
        // The fullscreen vertex stage reads attribute 0 as a 2D position: one big triangle.
        float[] tri = {-1f, -1f, 0f, 3f, -1f, 0f, -1f, 3f, 0f};
        glBindBuffer(GL_ARRAY_BUFFER, vbo);
        glBufferData(GL_ARRAY_BUFFER, tri, GL_DYNAMIC_DRAW);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glBindVertexArray(0);
        probeProgram.unbind();
        float[] one = new float[4];
        glReadPixels(SIZE / 2, SIZE / 2, 1, 1, GL_RGBA, GL_FLOAT, one);
        return one;
    }

    @Test
    void theMediumIsDrawnOverSkyAndNeverOverANearerSurface() {
        VolumeFrame f = frame();
        drawScene(Float.POSITIVE_INFINITY);
        volume.render(f);
        float[] sky = readColor();
        float lit = 0f;
        for (int i = 0; i < sky.length; i += 4) lit += sky[i] + sky[i + 1] + sky[i + 2];
        assertTrue(lit / (SIZE * SIZE) > 0.05f, "puffs over an empty sky add light, mean " + lit / (SIZE * SIZE));
        int[] textures = volume.textures();
        for (int t : textures) assertNotEquals(0, t, "the buffer, its distances and both cascades exist");
        assertTrue(volume.gpuBytes() > 2L * 256 * 256 * 32 * 8, "two cascades alone are 33 MiB");

        // A wall 20 blocks away stands in front of the slab everywhere (its nearest point is 100 up).
        drawScene(20f);
        volume.render(f);
        float[] wall = readColor();
        for (int i = 0; i < wall.length; i += 4) {
            assertEquals(0.5f, wall[i], 1e-3f, "pixel " + i / 4);
            assertEquals(0.5f, wall[i + 2], 1e-3f, "pixel " + i / 4);
        }
    }

    @Test
    void anInterleavedMarchSettlesOnTheSamePicture() {
        VolumeFrame f = frame();
        float[] full = settle(f, 1);
        float[] quarter = settle(f, 2);
        // One pixel of each 2x2 block a frame: after a few rounds every pixel has been marched, and
        // the buffer holds what the full march drew, to within the dither's grain.
        double difference = 0, light = 0;
        for (int i = 0; i < full.length; i += 4) {
            for (int c = 0; c < 3; c++) {
                difference += Math.abs(full[i + c] - quarter[i + c]);
                light += full[i + c];
            }
        }
        assertTrue(light / (SIZE * SIZE) > 0.05, "the full march drew the puffs");
        assertTrue(difference < 0.06 * light, "mean difference " + difference / light + " of the picture's light");
        // And no pixel was left as the black sky it started as where the full march has cloud.
        int holes = 0;
        for (int i = 0; i < full.length; i += 4) {
            if (full[i] > 0.2f && quarter[i] < 0.02f) holes++;
        }
        assertEquals(0, holes, "pixels the interleaved march never filled");
    }

    /**
     * A module that says where its slab is empty is drawn as it was without saying so: the puffs fill the lowest
     * quarter of a slab four times as tall, seen from below it and from high up inside it.
     */
    @Test
    void jumpingEmptyAirDrawsTheSamePicture() {
        String low = VolumeSources.sample().module()
            .replace("float h = (p.y - uVolLightSlab.x) * uVolLightSlab.z;",
                "float h = (p.y - uVolLightSlab.x) * uVolLightSlab.z * 4.0;");
        assertNotEquals(VolumeSources.sample().module(), low, "the sample module's height line");
        String clear = low + """

            #define VOL_MODULE_CLEAR 1
            float volClear(vec3 p, vec3 dir, float bend) {
                float above = p.y - (uVolLightSlab.x + 0.25 / uVolLightSlab.z);
                if (above <= 0.0) return 0.0;
                return dir.y < -1e-4 ? above / -dir.y : 1e5;
            }
            """;
        for (boolean fromAbove : new boolean[] {false, true}) {
            float[] stepped = settleModule(low, fromAbove), jumped = settleModule(clear, fromAbove);
            double difference = 0, light = 0;
            for (int i = 0; i < stepped.length; i++) {
                if (i % 4 == 3) continue;
                difference += Math.abs(stepped[i] - jumped[i]);
                light += stepped[i];
            }
            assertTrue(light / (SIZE * SIZE) > 0.05, "the puffs are drawn, from above: " + fromAbove);
            assertTrue(difference < 0.06 * light, "mean difference " + difference / light + " of the picture's light, "
                + "from above: " + fromAbove);
        }
    }

    /**
     * A curved slab comes down to the horizon: looking level from under it, a flat one leaves the rows just over
     * the horizon empty, and one that sinks by its own height in 1,500 blocks fills them, and none far below.
     */
    @Test
    void aCurvedSlabReachesTheHorizon() {
        ShaderProgram march = ShaderProgram.adopt(volume.marchProgram(0));
        march.bind();
        march.setVec3("uVolSamplePuff", new Vector3f(PUFF_SPACING, 0.3f, 1f));
        glUseProgram(0);
        float[] light = new float[2], below = new float[2];
        for (int curved = 0; curved < 2; curved++) {
            VolumeFrame f = frame();
            f.view.identity();
            f.curve = curved * SLAB_BOTTOM / (1500f * 1500f);
            float[] pixels = settle(f, 1);
            // Row 0 is the lowest: the horizon lies between rows SIZE / 2 - 1 and SIZE / 2.
            for (int x = 0; x < SIZE; x++) {
                light[curved] += pixels[4 * ((SIZE / 2) * SIZE + x)];
                below[curved] += pixels[4 * ((SIZE / 4) * SIZE + x)];
            }
        }
        assertTrue(light[0] < 0.01f * SIZE, "level: nothing at the horizon, but " + light[0] / SIZE);
        assertTrue(light[1] > 0.05f * SIZE, "curved: medium at the horizon, but " + light[1] / SIZE);
        assertTrue(below[1] < 0.01f * SIZE, "and none on the ground, but " + below[1] / SIZE);
    }

    /** {@link #settle}'s picture of `module` in a slab four times as tall, from the ground or from its upper part. */
    private float[] settleModule(String module, boolean fromAbove) {
        volume.close();
        volume = CendaRender.createVolume(new VolumeSources(module, VolumeSources.sample().entryModule(),
            java.util.List.of(""), ""));
        setSampleUniforms();
        VolumeFrame f = frame();
        f.slabTop = SLAB_BOTTOM + 4f * (SLAB_TOP - SLAB_BOTTOM);
        if (fromAbove) {
            f.camera.set(0f, f.slabTop - 20f, 0f);
            f.view.identity().rotateX((float) Math.toRadians(50)).translate(0f, -f.camera.y, 0f);
        }
        return settle(f, 1);
    }

    /**
     * The eye inside thick medium, sliding past the edge of a near wall: the sky it uncovers stays hidden. The
     * wall's own rays hold next to none of the medium, and mixed into their neighbours they drew a bright
     * outline along the edge (the sky here is ten times brighter than the medium can be).
     */
    @Test
    void noOutlineIsDrawnAroundASurfaceInsideTheMedium() {
        ShaderProgram march = ShaderProgram.adopt(volume.marchProgram(0));
        march.bind();
        march.setVec3("uVolSamplePuff", new Vector3f(4096f, 0.3f, 1f));
        glUseProgram(0);
        VolumeFrame f = frame();
        float eyeY = 0.5f * (SLAB_BOTTOM + SLAB_TOP);
        f.flags = VolumeFrame.LIGHT | VolumeFrame.DRAW | VolumeFrame.RESET_HISTORY;
        int skyPixels = 0, wallPixels = 0;
        for (int i = 0; i < 24; i++) {
            // Still at first, then moving a pixel or two a frame.
            float x = 0.04f * Math.max(0, i - 8);
            f.camera.set(x, eyeY, 0f);
            f.view.identity().translate(-x, -eyeY, 0f);
            glClearColor(10f, 10f, 10f, 1f);
            drawWallEdge(f.view, 1.5f, eyeY);
            float[] depth = new float[SIZE * SIZE];
            glReadPixels(0, 0, SIZE, SIZE, GL_DEPTH_COMPONENT, GL_FLOAT, depth);
            volume.render(f);
            f.flags = VolumeFrame.LIGHT | VolumeFrame.DRAW;
            float[] picture = readColor();
            for (int px = 0; px < depth.length; px++) {
                if (depth[px] < 1f) {
                    wallPixels++;
                    continue;
                }
                skyPixels++;
                assertTrue(picture[px * 4] < 1.5f, "frame " + i + ", pixel " + px % SIZE + "," + px / SIZE
                    + ": the sky shows through the medium, " + picture[px * 4]);
            }
        }
        assertTrue(skyPixels > 0 && wallPixels > 0, "the edge is in view");
    }

    /**
     * Far land that has dissolved into the sky cannot be told from it, so neither can the medium before it: a wall of
     * the sky's own colour leaves no line along its edge, with the eye inside the medium and sliding along. Where it
     * has only half gone the medium behind it is cut off for the other half.
     */
    @Test
    void landThatHasDissolvedIntoTheSkyLeavesNoOutlineInTheMedium() {
        float gone = farWallDifference(1010f, 1000f), going = farWallDifference(730f, 1000f), solid = farWallDifference(730f, 0f);
        assertTrue(gone < 2e-3f, "the edge of land that is gone shows by " + gone);
        assertTrue(solid > 0.02f, "land that never dissolves hides the medium behind it: " + solid);
        assertTrue(going > 0.2f * solid && going < 0.6f * solid, "and land half gone about half of it: " + going + " of " + solid);
    }

    /** The most a wall of the sky's colour {@code distance} blocks off changes the picture. */
    private float farWallDifference(float distance, float dissolveEnd) {
        float[][] pictures = new float[2][];
        VolumeSettings settings = volume.settings();
        settings.interleave = 2;
        for (int wall = 0; wall < 2; wall++) {
            // A new pass's frames are dithered alike.
            volume.close();
            volume = CendaRender.createVolume(VolumeSources.sample());
            volume.settings(settings);
            setSampleUniforms();
            ShaderProgram march = ShaderProgram.adopt(volume.marchProgram(0));
            march.bind();
            march.setVec3("uVolSamplePuff", new Vector3f(PUFF_SPACING, 0.002f, 1f));
            glUseProgram(0);
            VolumeFrame f = frame();
            f.fadeStart = 980f;
            f.fadeEnd = 1000f;
            f.dissolveStart = 100f;
            f.dissolveEnd = dissolveEnd;
            float eyeY = SLAB_BOTTOM + 0.4f * (SLAB_TOP - SLAB_BOTTOM);
            f.flags = VolumeFrame.LIGHT | VolumeFrame.DRAW | VolumeFrame.RESET_HISTORY;
            for (int i = 0; i < 24; i++) {
                float x = 2f * i;
                f.camera.set(x, eyeY, 0f);
                f.view.identity().translate(-x, -eyeY, 0f);
                glClearColor(0.5f, 0.5f, 0.5f, 1f);
                drawWallEdge(f.view, wall == 1 ? distance : -10f, eyeY, 3000f);
                volume.render(f);
                f.flags = VolumeFrame.LIGHT | VolumeFrame.DRAW;
            }
            pictures[wall] = readColor();
        }
        float most = 0f;
        for (int i = 0; i < pictures[0].length; i++) most = Math.max(most, Math.abs(pictures[0][i] - pictures[1][i]));
        return most;
    }

    /** Clears to the current clear colour and draws a grey wall at z = -distance over x < 0. */
    private void drawWallEdge(Matrix4f view, float distance, float y) {
        drawWallEdge(view, distance, y, 100f);
    }

    /** ... {@code r} blocks wide, and as much up and down. */
    private void drawWallEdge(Matrix4f view, float distance, float y, float r) {
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glViewport(0, 0, SIZE, SIZE);
        glDisable(GL_BLEND);
        glDisable(GL_CULL_FACE);
        glDisable(GL_SCISSOR_TEST);
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(GL_LESS);
        glDepthMask(true);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        float b = y - r, t = y + r, z = -distance;
        float[] v = {-r, b, z, 0f, b, z, 0f, t, z, -r, b, z, 0f, t, z, -r, t, z};
        glBindBuffer(GL_ARRAY_BUFFER, vbo);
        glBufferData(GL_ARRAY_BUFFER, v, GL_DYNAMIC_DRAW);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        flatProgram.bind();
        flatProgram.setMat4("uProjection", projection);
        flatProgram.setMat4("uView", view);
        flatProgram.setVec3("uColor", new Vector3f(0.5f));
        glBindVertexArray(vao);
        glDrawArrays(GL_TRIANGLES, 0, 6);
        glBindVertexArray(0);
        flatProgram.unbind();
    }

    /** Draws the sample medium over an empty sky for sixteen frames at {@code interleave} and reads it back. */
    private float[] settle(VolumeFrame f, int interleave) {
        VolumeSettings settings = volume.settings();
        settings.interleave = interleave;
        volume.settings(settings);
        f.flags = VolumeFrame.LIGHT | VolumeFrame.DRAW | VolumeFrame.RESET_HISTORY;
        for (int i = 0; i < 16; i++) {
            drawScene(Float.POSITIVE_INFINITY);
            volume.render(f);
            f.flags = VolumeFrame.LIGHT | VolumeFrame.DRAW;
        }
        return readColor();
    }

    @Test
    void theLightVolumeIsBakedWholeFirstAndInSharesAfter() {
        VolumeFrame f = frame();
        drawScene(Float.POSITIVE_INFINITY);
        volume.render(f);
        assertEquals(64, volume.lastBake(), "every layer of both cascades on the first frame");
        int total = 0, most = 0;
        for (int i = 0; i < 40; i++) {
            drawScene(Float.POSITIVE_INFINITY);
            volume.render(f);
            total += volume.lastBake();
            most = Math.max(most, volume.lastBake());
        }
        assertTrue(most <= 4, "a frame's share is a few layers, not " + most);
        assertTrue(total >= 32, "40 frames cover at least the near cascade once: " + total);
        // Only drawing bakes nothing.
        f.flags = VolumeFrame.DRAW;
        drawScene(Float.POSITIVE_INFINITY);
        volume.render(f);
        assertEquals(0, volume.lastBake());
    }

    @Test
    void aPuffShadesWhatLiesUnderItAndTheGapsStayLit() {
        VolumeFrame f = frame();
        drawScene(Float.POSITIVE_INFINITY);
        volume.render(f);
        // The lattice is fullest where both sines peak (a quarter spacing in) and clear half a spacing on.
        float puff = PUFF_SPACING * 0.25f, gap = PUFF_SPACING * 0.75f;
        float[] under = probe(puff, SLAB_BOTTOM + 2f, puff);
        float[] top = probe(puff, SLAB_TOP - 2f, puff);
        float[] clear = probe(gap, SLAB_BOTTOM + 2f, gap);
        assertTrue(under[0] > 1.0f, "the light has crossed the whole puff: " + under[0]);
        assertTrue(top[0] < 0.25f * under[0], "and almost none of it at its top: " + top[0]);
        assertEquals(0f, clear[0], 1e-3f, "nothing shades the gap");
        assertEquals(0f, clear[1], 1e-3f);
        assertTrue(under[1] > 0.1f && under[1] < under[0], "the sky's depth is reach-limited: " + under[1]);
        assertEquals(0f, under[2], 1e-6f, "no second light");

        // A slanted light casts the shadow downstream: under the gap now, a slab's height times
        // the slope away from the puff.
        f.lightDirection[0].set(1f, 1f, 0f).normalize();
        f.flags = VolumeFrame.LIGHT | VolumeFrame.DRAW | VolumeFrame.REBUILD_LIGHT;
        drawScene(Float.POSITIVE_INFINITY);
        volume.render(f);
        float height = 0.3f * (SLAB_TOP - SLAB_BOTTOM);  // the puff's body is the slab's lower half
        float[] slanted = probe(puff - height, SLAB_BOTTOM + 2f, puff);
        float[] upstream = probe(puff + 3f * (SLAB_TOP - SLAB_BOTTOM), SLAB_BOTTOM + 2f, gap);
        assertTrue(slanted[0] > 0.5f, "the shadow falls away from the light: " + slanted[0]);
        assertTrue(upstream[0] < slanted[0], "not toward it: " + upstream[0]);
    }

    @Test
    void theVolumeIsTheSameFromAnyRenderOrigin() {
        VolumeFrame f = frame();
        f.flags = VolumeFrame.LIGHT | VolumeFrame.DRAW | VolumeFrame.REBUILD_LIGHT;
        drawScene(Float.POSITIVE_INFINITY);
        volume.render(f);
        float puff = PUFF_SPACING * 0.25f;
        float[] before = probe(puff, SLAB_BOTTOM + 10f, puff);
        // The same world, re-based 4096 blocks east and far from zero: the sample medium is in
        // render space, so its lattice must be shifted back by hand (a real medium is world-anchored).
        long shift = (1L << 32) + 4096;
        f.originX = shift;
        f.camera.set(0f, 0f, 0f);
        drawScene(Float.POSITIVE_INFINITY);
        volume.render(f);
        float[] after = probe(puff, SLAB_BOTTOM + 10f, puff, shift, 0, 0);
        // 4096 + 2^32 is a whole number of lattice spacings (256), so the puffs sit where they did.
        assertEquals(before[0], after[0], 0.02f * Math.max(1f, before[0]));
        assertEquals(before[1], after[1], 0.02f * Math.max(1f, before[1]));
    }

    /**
     * Receivers draw before the pass, so they read last frame's volume: when the render origin steps in between, a
     * point keeps its shadow (it took the one 64 blocks away for a frame, and the whole world blinked).
     */
    @Test
    void theMediumLooksTheSameFromAnyHeight() {
        float[][] pictures = new float[2][];
        VolumeSettings settings = volume.settings();
        for (int i = 0; i < 2; i++) {
            // A new pass's frames are dithered alike.
            volume.close();
            volume = CendaRender.createVolume(VolumeSources.sample());
            volume.settings(settings);
            setSampleUniforms();
            float up = i * 65536f;
            VolumeFrame f = frame();
            f.camera.set(0f, up, 0f);
            f.view.translate(0f, -up, 0f);
            f.slabBottom += up;
            f.slabTop += up;
            pictures[i] = settle(f, 1);
        }
        double sum = 0;
        for (int i = 0; i < pictures[0].length; i++) sum += Math.abs(pictures[0][i] - pictures[1][i]);
        // Directions once went through the eye's place in the world, and rounded off with it: level lines.
        assertTrue(sum / pictures[0].length < 1e-3, "the picture changes with height by " + sum / pictures[0].length);
    }

    @Test
    void aReaderWhoseOriginSteppedSinceTheBakeSeesTheSameShadows() {
        VolumeFrame f = frame();
        f.flags = VolumeFrame.LIGHT | VolumeFrame.DRAW | VolumeFrame.REBUILD_LIGHT;
        drawScene(Float.POSITIVE_INFINITY);
        volume.render(f);
        float puff = PUFF_SPACING * 0.25f, gap = PUFF_SPACING * 0.75f, y = SLAB_BOTTOM + 10f;
        for (float at : new float[] {puff, gap}) {
            float[] here = probe(at, y, at);
            float[] stepped = probe(at - 64f, y - 32f, at + 64f, 64, 32, -64);
            assertArrayEquals(here, stepped, 1e-3f * Math.max(1f, here[0]), "the point at " + at);
        }
    }

    @Test
    void thePassRestoresTheGlStateItChanges() {
        drawScene(Float.POSITIVE_INFINITY);
        // State a host could plausibly hold, every piece distinct from the pass's own.
        int[] marker2d = new int[5];
        for (int i = 0; i < 5; i++) {
            marker2d[i] = glGenTextures();
            glActiveTexture(GL_TEXTURE0 + UNITS_2D[i]);
            glBindTexture(GL_TEXTURE_2D, marker2d[i]);
        }
        int[] marker3d = new int[2];
        for (int i = 0; i < 2; i++) {
            marker3d[i] = glGenTextures();
            glActiveTexture(GL_TEXTURE0 + UNITS_3D[i]);
            glBindTexture(GL_TEXTURE_3D, marker3d[i]);
        }
        // A sampler object on a unit the pass uses (Skia left one on unit 1 once, and terrain smeared).
        int sampler = glGenSamplers();
        glSamplerParameteri(sampler, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glBindSampler(UNITS_2D[1], sampler);
        glBindSampler(UNITS_3D[0], sampler);
        glActiveTexture(GL_TEXTURE0 + 3);
        flatProgram.bind();
        glBindVertexArray(vao);
        glEnable(GL_DEPTH_TEST);
        glEnable(GL_BLEND);
        glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ZERO);
        glEnable(GL_CULL_FACE);
        glEnable(GL_SCISSOR_TEST);
        glScissor(0, 0, SIZE, SIZE);
        glDepthMask(true);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, fbo);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
        glViewport(1, 2, SIZE - 3, SIZE - 4);

        VolumeFrame f = frame();
        volume.render(f);   // allocates everything and bakes whole
        volume.render(f);   // the steady path

        assertEquals(flatProgram.getProgramId(), glGetInteger(GL_CURRENT_PROGRAM));
        assertEquals(vao, glGetInteger(GL_VERTEX_ARRAY_BINDING));
        assertEquals(GL_TEXTURE0 + 3, glGetInteger(GL_ACTIVE_TEXTURE));
        assertEquals(fbo, glGetInteger(GL_DRAW_FRAMEBUFFER_BINDING));
        assertEquals(0, glGetInteger(GL_READ_FRAMEBUFFER_BINDING));
        int[] viewport = new int[4];
        glGetIntegerv(GL_VIEWPORT, viewport);
        assertArrayEquals(new int[] {1, 2, SIZE - 3, SIZE - 4}, viewport);
        assertTrue(glIsEnabled(GL_DEPTH_TEST));
        assertTrue(glIsEnabled(GL_BLEND));
        assertTrue(glIsEnabled(GL_CULL_FACE));
        assertTrue(glIsEnabled(GL_SCISSOR_TEST));
        assertTrue(glGetBoolean(GL_DEPTH_WRITEMASK));
        assertEquals(GL_SRC_ALPHA, glGetInteger(GL_BLEND_SRC_RGB));
        assertEquals(GL_ONE_MINUS_SRC_ALPHA, glGetInteger(GL_BLEND_DST_RGB));
        assertEquals(GL_ONE, glGetInteger(GL_BLEND_SRC_ALPHA));
        assertEquals(GL_ZERO, glGetInteger(GL_BLEND_DST_ALPHA));
        for (int i = 0; i < 5; i++) {
            glActiveTexture(GL_TEXTURE0 + UNITS_2D[i]);
            assertEquals(marker2d[i], glGetInteger(GL_TEXTURE_BINDING_2D), "2D unit " + UNITS_2D[i]);
            assertEquals(0, glGetInteger(GL_TEXTURE_BINDING_3D), "the 3D target of 2D unit " + UNITS_2D[i]);
            assertEquals(i == 1 ? sampler : 0, glGetInteger(GL_SAMPLER_BINDING), "sampler on unit " + UNITS_2D[i]);
        }
        for (int i = 0; i < 2; i++) {
            glActiveTexture(GL_TEXTURE0 + UNITS_3D[i]);
            assertEquals(marker3d[i], glGetInteger(GL_TEXTURE_BINDING_3D), "3D unit " + UNITS_3D[i]);
            assertEquals(i == 0 ? sampler : 0, glGetInteger(GL_SAMPLER_BINDING), "sampler on unit " + UNITS_3D[i]);
        }
        assertEquals(GL_NO_ERROR, glGetError());
    }
}
