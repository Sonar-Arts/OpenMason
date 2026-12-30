package com.openmason.engine.voxel.terrain;

import com.openmason.engine.diagnostics.GpuMemoryTracker;
import com.openmason.engine.rendering.RenderOrigin;
import com.openmason.engine.rendering.lighting.MasonLights;
import com.openmason.engine.rendering.model.draw.JointPaletteTexture;
import com.openmason.engine.rendering.model.draw.ModelGpuMesh;
import com.openmason.engine.rendering.model.draw.ModelSkinGlsl;
import com.openmason.engine.rendering.shaders.ShaderProgram;
import com.openmason.engine.rendering.shadow.ShadowCascade;
import com.openmason.engine.rig.PackedSkin;
import com.openmason.engine.rig.RigMorphs;
import com.openmason.engine.voxel.terrain.frozen.ChunkShadowShader;
import com.openmason.engine.voxel.world.BlockFlags;
import com.openmason.engine.voxel.world.CubeStream;
import com.openmason.engine.voxel.world.CubeWorld;
import com.openmason.engine.voxel.world.StreamBudget;
import com.openmason.engine.voxel.world.StreamCenter;
import com.openmason.engine.voxel.world.StreamEvents;
import org.joml.Matrix4f;
import org.joml.Vector3f;
import org.junit.jupiter.api.AfterEach;
import org.junit.jupiter.api.BeforeEach;
import org.junit.jupiter.api.Test;
import org.lwjgl.BufferUtils;
import org.lwjgl.opengl.GL;

import java.lang.foreign.MemorySegment;
import java.nio.ByteBuffer;
import java.nio.FloatBuffer;
import java.util.ArrayList;
import java.util.List;

import static org.junit.jupiter.api.Assertions.assertArrayEquals;
import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertNotEquals;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;
import static org.lwjgl.glfw.GLFW.*;
import static org.lwjgl.opengl.GL33C.*;

/**
 * The native shadow passes on a real GL context (opt in with {@code -Dopenmason.mms.gl=true}) against the way hosts drew
 * them before: the terrain through the old depth shader ({@code frozen}), depth for depth; the casters one by one
 * through the engine's model GLSL. Skinned, morphed and rigid models, several to a caster, in a toy world with cut-out
 * plants and glass, far from world zero. The state guard is on and the host leaves junk bound.
 */
class ShadowPassGlTest {

    private static final int SIZE = 512, BLOCK_UNIT = 1, SHADOW_UNIT = 6;
    private static final long FAR_X = 1L << 21;  // blocks; the toy world is the same everywhere
    private static final short SOLID = (short) (BlockFlags.CUBE | BlockFlags.OPAQUE | BlockFlags.SKY_OPAQUE | BlockFlags.VIS_OPAQUE);

    private long window;
    private NativePassCheck nativePasses;
    private int blocks, junkSampler, junkTexture;
    private int framebuffer, depth;
    private ShaderProgram terrainShader, modelShader;

    @BeforeEach
    void createContext() {
        assumeTrue(Boolean.getBoolean("openmason.mms.gl"), "opt in with -Dopenmason.mms.gl=true");
        assertTrue(glfwInit(), "GLFW display unavailable");
        glfwDefaultWindowHints();
        glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
        glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
        glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);
        window = glfwCreateWindow(16, 16, "shadow pass test", 0, 0);
        assertNotEquals(0, window);
        glfwMakeContextCurrent(window);
        GL.createCapabilities();
        RenderOrigin.reset();
        nativePasses = NativePassCheck.start();

        // Texture layers with holes: every other texel column of odd ones.
        ByteBuffer texels = BufferUtils.createByteBuffer(16 * 16 * 16 * 4);
        for (int i = 0; i < 16 * 16 * 16; i++) texels.putInt(i % 2 == 1 && i / 256 % 2 == 1 ? 0 : -1);
        blocks = glGenTextures();
        glBindTexture(GL_TEXTURE_2D_ARRAY, blocks);
        glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_RGBA8, 16, 16, 16, 0, GL_RGBA, GL_UNSIGNED_BYTE, texels.flip());
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        junkTexture = glGenTextures();
        glBindTexture(GL_TEXTURE_2D_ARRAY, junkTexture);
        glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
        junkSampler = glGenSamplers();
        glSamplerParameteri(junkSampler, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glSamplerParameteri(junkSampler, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

        depth = glGenTextures();
        glBindTexture(GL_TEXTURE_2D, depth);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, SIZE, SIZE, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, (ByteBuffer) null);
        glBindTexture(GL_TEXTURE_2D, 0);
        framebuffer = glGenFramebuffers();
        glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, depth, 0);
        glDrawBuffer(GL_NONE);
        glReadBuffer(GL_NONE);
        assertEquals(GL_FRAMEBUFFER_COMPLETE, glCheckFramebufferStatus(GL_FRAMEBUFFER));

        terrainShader = ChunkShadowShader.create();
        modelShader = new ShaderProgram();
        modelShader.createVertexShader("#version 330 core\nlayout (location = 0) in vec3 aPos;\n" + ModelSkinGlsl.VERTEX + """
            uniform mat4 model, view, projection;
            void main() { gl_Position = projection * view * model * skinPosition(morphPosition(aPos)); }
            """);
        modelShader.createFragmentShader("#version 330 core\nvoid main() {}\n");
        modelShader.link();
        modelShader.bind();
        modelShader.setInt("u_jointPalette", JointPaletteTexture.DEFAULT_UNIT);
        modelShader.setInt("u_skinInfluences", ModelSkinGlsl.INFLUENCES_UNIT);
        // shaders/model/morph.glsl: samplers of different types must not share a unit
        modelShader.setInt("u_morphDeltas", 33);
        modelShader.setInt("u_morphNormalDeltas", 34);
        modelShader.setInt("u_morphWeights", 35);
        modelShader.setBool("u_skinned", true);
        modelShader.unbind();
    }

    @AfterEach
    void destroyContext() {
        if (window == 0) return;
        terrainShader.cleanup();
        modelShader.cleanup();
        RenderOrigin.reset();
        nativePasses.stop();
        int error = glGetError();
        GL.setCapabilities(null);
        glfwDestroyWindow(window);
        glfwTerminate();
        window = 0;
        assertEquals(GL_NO_ERROR, error, "GL error during the test");
        nativePasses.assertClean();
    }

    // ---- the scene ----

    /** A settled toy world: ground, plants whose texture has holes, a glass wall. */
    private static final class Scene implements AutoCloseable {
        final MemorySegment generator = CubeStream.createTestGenerator(7);
        final CubeWorld world = CubeWorld.createForGenerator(-384, 640, 0, generator);
        final CubeStream stream;
        final MasonTerrain terrain = MasonTerrain.create();
        final TerrainCubes cubes = terrain.createCubes(new TerrainCubes.Settings(-12, 20, 5f, 0.25f, true, true, true, 64));
        final long surface;

        Scene() throws InterruptedException {
            int leaves = 5, glass = 6;
            world.setBlockTable(new short[] {0, SOLID, SOLID, (short) (BlockFlags.TRANSLUCENT | BlockFlags.TRANSPARENT), SOLID,
                (short) BlockFlags.TRANSPARENT, (short) (BlockFlags.CUBE | BlockFlags.TRANSLUCENT | BlockFlags.TRANSPARENT)});
            world.defineLayer(0, CubeWorld.LAYER_SAVED | CubeWorld.LAYER_NETWORK);
            world.setFluid(0, 3, new float[] {0.875f, 0.75f, 0.65f, 0.5f, 0.4f, 0.3f, 0.2f, 0.1f});
            float[] uv = {0, 0, 1, 0, 1, 1, 0, 1}, up = {0, 1, 0};
            world.defineModel(1, List.of(
                new CubeWorld.ModelQuad(new float[] {0, 0, 0, 1, 0, 1, 1, 1, 1, 0, 1, 0}, uv, up, 5, 6, CubeWorld.MODEL_CUTOUT),
                new CubeWorld.ModelQuad(new float[] {1, 0, 0, 0, 0, 1, 0, 1, 1, 1, 1, 0}, uv, up, 4, 6, 0)));
            world.bindBlockModel(leaves, -1, 0, 1);
            stream = CubeStream.create(world, null, generator, 4, CubeStream.MESH_SMOOTH_LIGHTING | CubeStream.MESH_GREEDY);
            stream.setCenters(StreamCenter.of(FAR_X + 8, 20, 8, 64, 32));
            settle();
            surface = world.surfaceY(FAR_X + 8, 8);
            for (int i = 0; i < 9; i++) {
                world.set(FAR_X + 4 + i, surface + 1, 5, leaves);
                for (int y = 1; y < 4; y++) world.set(FAR_X + 4 + i, surface + y, 14, i % 2 == 0 ? glass : 1);
            }
            settle();
            assertTrue(cubes.stats().meshes(TerrainCubes.Layer.STAMP) > 0, "plants have meshes");
        }

        private void settle() throws InterruptedException {
            long end = System.currentTimeMillis() + 30_000;
            for (int quiet = 0; quiet < 40 && System.currentTimeMillis() < end; ) {
                StreamEvents ev = stream.tick(StreamBudget.UNLIMITED);
                for (int i = 0; i < ev.count(); i++) {
                    if (ev.type(i) == CubeStream.EV_REMESHED) cubes.accept(stream.mesh(ev.mesh(i)), true);
                }
                quiet = ev.count() == 0 && stream.stats().workIdle() ? quiet + 1 : 0;
                Thread.sleep(1);
            }
        }

        @Override
        public void close() {
            cubes.close();
            terrain.close();
            stream.close();
            world.close();
            CubeStream.destroyTestGenerator(generator);
        }
    }

    /** One model of a caster as the test draws it both ways. */
    private record Figure(ModelGpuMesh mesh, int[] ranges, float[] joints, Matrix4f base, float[] weights) {
    }

    /** A box of two joints: its top follows the second, its middle both; one shape key widens the bottom. */
    private static ModelGpuMesh box(boolean morphs) {
        float[] positions = new float[12 * 3];
        int[] ranges = new int[24];
        short[] influences = new short[3 * 4 * 2 + 4 * 2];
        int record = 0;
        for (int ring = 0; ring < 3; ring++) {
            for (int c = 0; c < 4; c++) {
                int v = ring * 4 + c;
                positions[v * 3] = c == 0 || c == 3 ? -0.4f : 0.4f;
                positions[v * 3 + 1] = ring * 0.9f;
                positions[v * 3 + 2] = c < 2 ? -0.3f : 0.3f;
                ranges[v * 2] = record;
                ranges[v * 2 + 1] = ring == 1 ? 2 : 1;
                if (ring == 1) {
                    influences[record * 2 + 1] = (short) 30000;
                    record++;
                }
                influences[record * 2] = (short) (ring == 0 ? 0 : 1);
                influences[record * 2 + 1] = (short) (ring == 1 ? 35535 : 65535);
                record++;
            }
        }
        List<Integer> indices = new ArrayList<>();
        for (int ring = 0; ring < 2; ring++) {
            for (int c = 0; c < 4; c++) {
                int a = ring * 4 + c, b = ring * 4 + (c + 1) % 4;
                indices.addAll(List.of(a, b, b + 4, a, b + 4, a + 4));
            }
        }
        indices.addAll(List.of(8, 9, 10, 8, 10, 11));
        ModelGpuMesh mesh = new ModelGpuMesh(false, GpuMemoryTracker.Category.ENTITY_MESH);
        mesh.upload(positions, new float[24], indices.stream().mapToInt(i -> i).toArray());
        mesh.updateSkin(new PackedSkin(ranges, influences));
        if (morphs) {
            mesh.updateMorphs(RigMorphs.create(12, List.of("narrow", "wide"), new float[] {0, 0, 1, 0.25f, 0, 1},
                new int[] {0, 1, 5}, new int[] {8, 0, 1, 2, 3},
                new float[] {0, 0.5f, 0, -1, 0, 0, 1, 0, 0, 1, 0, 0, -1, 0, 0}, null));
        }
        return mesh;
    }

    private static float[] joints(float lean) {
        float[] out = new float[32];
        new Matrix4f().rotateY(lean).get(out, 0);
        new Matrix4f().translate(lean * 0.5f, 0.1f, 0).rotateZ(-lean).get(out, 16);
        return out;
    }

    // ---- drawing it the old way ----

    /** Draws into the reference depth the way hosts did: the terrain, then every model on its own. */
    private float[] reference(Matrix4f view, Matrix4f projection, float offsetFactor, float offsetUnits, Runnable terrain,
                              List<Figure> figures) {
        glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
        glViewport(0, 0, SIZE, SIZE);
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(GL_LESS);
        glDisable(GL_CULL_FACE);
        glEnable(GL_POLYGON_OFFSET_FILL);
        glPolygonOffset(offsetFactor, offsetUnits);
        glClear(GL_DEPTH_BUFFER_BIT);
        glActiveTexture(GL_TEXTURE0 + BLOCK_UNIT);
        glBindTexture(GL_TEXTURE_2D_ARRAY, blocks);
        glActiveTexture(GL_TEXTURE0);
        terrainShader.bind();
        terrainShader.setUniform("u_lightViewProj", new Matrix4f(projection).mul(view));
        terrain.run();
        modelShader.bind();
        modelShader.setMat4("view", view);
        modelShader.setMat4("projection", projection);
        try (JointPaletteTexture palette = new JointPaletteTexture()) {
            for (Figure f : figures) {
                modelShader.setMat4("model", f.base);
                palette.upload(BufferUtils.createFloatBuffer(f.joints.length).put(f.joints).flip());
                palette.bind(JointPaletteTexture.DEFAULT_UNIT);
                f.mesh.bindSkinInfluences(ModelSkinGlsl.INFLUENCES_UNIT);
                boolean morphed = f.mesh.beginMorphs(modelShader, f.weights);
                glBindVertexArray(f.mesh.vao());
                for (int r = 0; r < f.ranges.length; r += 2) {
                    glDrawElements(GL_TRIANGLES, f.ranges[r + 1], GL_UNSIGNED_INT, f.ranges[r] * 4L);
                }
                if (morphed) ModelGpuMesh.endMorphs(modelShader);
            }
        }
        modelShader.unbind();
        glBindVertexArray(0);
        glDisable(GL_POLYGON_OFFSET_FILL);
        glDisable(GL_DEPTH_TEST);
        float[] out = new float[SIZE * SIZE];
        glBindTexture(GL_TEXTURE_2D, depth);
        glGetTexImage(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT, GL_FLOAT, out);
        glBindTexture(GL_TEXTURE_2D, 0);
        return out;
    }

    /** Every layer of the depth array on {@code unit}. */
    private static float[][] layers(int unit, int count) {
        FloatBuffer all = BufferUtils.createFloatBuffer(SIZE * SIZE * count);
        glActiveTexture(GL_TEXTURE0 + unit);
        glGetTexImage(GL_TEXTURE_2D_ARRAY, 0, GL_DEPTH_COMPONENT, GL_FLOAT, all);
        glActiveTexture(GL_TEXTURE0);
        float[][] out = new float[count][SIZE * SIZE];
        for (float[] layer : out) all.get(layer);
        return out;
    }

    private static int covered(float[] depth) {
        int n = 0;
        for (float d : depth) if (d < 1f) n++;
        return n;
    }

    /** The same picture where matrices were multiplied in another order: a few silhouette texels may fall elsewhere. */
    private static void assertClose(float[] expected, float[] now, String what) {
        int other = 0;
        for (int i = 0; i < expected.length; i++) if (Math.abs(expected[i] - now[i]) > 2e-6f) other++;
        assertTrue(other <= 40, what + ": " + other + " texels differ");
    }

    private void hostLeftovers() {
        glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
        glViewport(3, 4, 5, 6);
        glEnable(GL_BLEND);
        glEnable(GL_CULL_FACE);
        glActiveTexture(GL_TEXTURE0 + BLOCK_UNIT);
        glBindTexture(GL_TEXTURE_2D_ARRAY, junkTexture);
        glBindSampler(BLOCK_UNIT, junkSampler);
        terrainShader.bind();
    }

    private void assertHostLeftovers() {
        int[] viewport = new int[4];
        glGetIntegerv(GL_VIEWPORT, viewport);
        assertArrayEquals(new int[] {3, 4, 5, 6}, viewport);
        assertEquals(framebuffer, glGetInteger(GL_DRAW_FRAMEBUFFER_BINDING));
        assertTrue(glIsEnabled(GL_BLEND) && glIsEnabled(GL_CULL_FACE));
        assertEquals(GL_TEXTURE0 + BLOCK_UNIT, glGetInteger(GL_ACTIVE_TEXTURE));
        assertEquals(junkTexture, glGetInteger(GL_TEXTURE_BINDING_2D_ARRAY));
        assertEquals(junkSampler, glGetInteger(GL_SAMPLER_BINDING));
        assertEquals(terrainShader.getProgramId(), glGetInteger(GL_CURRENT_PROGRAM));
        glDisable(GL_BLEND);
        glDisable(GL_CULL_FACE);
        glBindSampler(BLOCK_UNIT, 0);
        glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
        glActiveTexture(GL_TEXTURE0);
        terrainShader.unbind();
    }

    /** Casters in a row over the ground, every third one a body and a coat. */
    private static List<List<Figure>> crowd(ModelGpuMesh plain, ModelGpuMesh keyed, Vector3f from) {
        List<List<Figure>> out = new ArrayList<>();
        int[] whole = {0, 54}, parts = {0, 24, 48, 6};
        for (int i = 0; i < 12; i++) {
            Matrix4f base = new Matrix4f().translation(from.x + i % 4 * 1.7f - 2.5f, from.y, from.z + i / 4 * 1.9f - 2f).rotateY(i);
            List<Figure> figures = new ArrayList<>();
            figures.add(new Figure(plain, i % 5 == 0 ? parts : whole, joints(i * 0.09f), base, null));
            if (i % 3 == 0) {
                figures.add(new Figure(keyed, whole, joints(i * 0.09f), new Matrix4f(base).scale(1.2f),
                    i % 2 == 0 ? null : new float[] {0.7f, 3f}));  // clamped to 1
            }
            out.add(figures);
        }
        return out;
    }

    private static void give(ShadowPass pass, List<List<Figure>> crowd, int first) {
        for (int c = pass.wanted(); c >= 0; c = pass.wanted()) {
            for (Figure f : crowd.get(c - first)) pass.addModel(c, f.mesh, f.ranges, f.joints, f.base, f.weights);
        }
    }

    private static int add(ShadowPass pass, List<List<Figure>> crowd, int passes) {
        int first = -1;
        for (List<Figure> figures : crowd) {
            Vector3f at = figures.get(0).base.getTranslation(new Vector3f());
            int c = pass.addCaster((double) RenderOrigin.blockX() + at.x, RenderOrigin.blockY() + at.y + 1.0,
                (double) RenderOrigin.blockZ() + at.z, 3f, 8f, passes);
            if (first < 0) first = c;
        }
        return first;
    }

    private static List<Figure> all(List<List<Figure>> crowd) {
        return crowd.stream().flatMap(List::stream).toList();
    }

    // ---- the tests ----

    @Test
    void bothPassesDrawWhatHostsDrew() throws InterruptedException {
        try (Scene scene = new Scene(); ShadowPass pass = ShadowPass.create(BLOCK_UNIT); ModelGpuMesh plain = box(false);
             ModelGpuMesh keyed = box(true)) {
            RenderOrigin.update(FAR_X + 8, scene.surface, 8);
            Vector3f ground = new Vector3f((float) (FAR_X + 8 - RenderOrigin.blockX()), scene.surface + 1 - RenderOrigin.blockY(),
                8 - RenderOrigin.blockZ());
            List<List<Figure>> crowd = crowd(plain, keyed, ground);

            // The sun: two of three cascades, at the offsets a host uses.
            pass.setSun(SIZE, 3, 2f, 4f);
            ShadowCascade[] cascades = new ShadowCascade[3];
            for (int i = 0; i < 3; i++) {
                ShadowCascade c = cascades[i] = new ShadowCascade();
                c.radius = 9 + 14 * i;
                c.centerRender.set(ground);
                c.lightViewRender.setLookAt(ground.x + 30, ground.y + 50, ground.z + 12, ground.x, ground.y, ground.z, 0, 1, 0);
                c.lightProj.setOrtho(-c.radius, c.radius, -c.radius, c.radius, 1, 140);
                c.lightProj.mul(c.lightViewRender, c.lightViewProjRender);
            }
            boolean[] update = {true, false, true};
            pass.clearCasters();
            int first = add(pass, crowd, ShadowPass.SUN | ShadowPass.POINT);
            pass.planSun(cascades, update);
            give(pass, crowd, first);
            hostLeftovers();
            pass.drawSun(scene.cubes, blocks);
            assertHostLeftovers();
            pass.bindSun(SHADOW_UNIT);
            float[][] sun = layers(SHADOW_UNIT, 3);
            for (int i = 0; i < 3; i += 2) {
                ShadowCascade c = cascades[i];
                Runnable terrain = () -> scene.cubes.drawLight(c.lightViewProjRender);
                float[] without = reference(c.lightViewRender, c.lightProj, 2f, 4f, terrain, List.of());
                float[] with = reference(c.lightViewRender, c.lightProj, 2f, 4f, terrain, all(crowd));
                assertTrue(covered(without) > SIZE * SIZE / 3, "the sun sees ground");
                int moved = 0;
                for (int t = 0; t < with.length; t++) if (with[t] != without[t]) moved++;
                assertTrue(moved > (i == 0 ? 4000 : 400), "casters stand on it: " + moved);  // the far one's texels are larger
                assertClose(with, sun[i], "cascade " + i);
            }
            ShadowPass.Stats stats = pass.stats();
            assertEquals(12, stats.casters());
            assertEquals(16, stats.models());
            assertEquals(2, stats.views()[0]);
            assertEquals(32, stats.instances()[0]);
            assertEquals(8, stats.draws()[0], "whole boxes, boxes in two parts, coats: four calls a view");

            // Terrain alone, texel for texel: holes, glass that casts nothing, everything.
            pass.clearCasters();
            pass.planSun(cascades, update);
            pass.drawSun(scene.cubes, blocks);
            pass.bindSun(SHADOW_UNIT);
            sun = layers(SHADOW_UNIT, 3);
            for (int i = 0; i < 3; i += 2) {
                ShadowCascade c = cascades[i];
                assertArrayEquals(reference(c.lightViewRender, c.lightProj, 2f, 4f,
                    () -> scene.cubes.drawLight(c.lightViewProjRender), List.of()), sun[i], "terrain of cascade " + i);
            }

            points(scene, pass, crowd, ground);
        }
    }

    /** A light among the plants and one among the crowd; then the crowd leaves. */
    private void points(Scene scene, ShadowPass pass, List<List<Figure>> crowd, Vector3f ground) {
        MasonLights.PointShadowSettings d = MasonLights.PointShadowSettings.defaults();
        float[] lights = {ground.x, ground.y + 1.5f, ground.z - 5.5f, ground.x + 0.4f, ground.y + 2.6f, ground.z + 1f};
        try (MasonLights.PointShadows shadows = MasonLights.PointShadows.create(
            new MasonLights.PointShadowSettings(2, SIZE, 9.5f, d.nearPlane(), 32f, 1f, 1f))) {
            for (int frame = 0; frame < 3; frame++) {
                pass.clearCasters();
                int first = frame == 2 ? 0 : add(pass, crowd, ShadowPass.POINT);
                ShadowPass.Exclusions exclusions = new ShadowPass.Exclusions();
                if (frame < 2) exclusions.add(1, first + 5);
                pass.planPoints(scene.cubes, shadows, lights, 2, exclusions);
                give(pass, crowd, first);
                hostLeftovers();
                pass.drawPoints(scene.cubes, shadows, blocks, SHADOW_UNIT);
                assertHostLeftovers();
                assertEquals(12, shadows.refreshes(), "still lights keep their terrain");
                float[][] live = layers(SHADOW_UNIT, 12);
                int facesWithCasters = 0;
                for (int layer = 0; layer < 12; layer++) {
                    int light = layer / 6, face = layer % 6;
                    MasonLights.View plan = shadows.view(light, face);
                    Matrix4f view = new Matrix4f().set(plan.view()), projection = new Matrix4f().set(plan.projection());
                    Runnable terrain = () -> scene.cubes.drawLight(new Matrix4f().set(shadows.view(light, face).viewProjection()));
                    float[] empty = withinReach(reference(view, projection, 1f, 1f, terrain, List.of()), projection);
                    List<Figure> casting = new ArrayList<>();
                    for (int c = 0; frame < 2 && c < crowd.size(); c++) if (light != 1 || c != 5) casting.addAll(crowd.get(c));
                    float[] expected = withinReach(reference(view, projection, 1f, 1f, terrain, casting), projection);
                    float[] now = withinReach(live[layer], projection);
                    String what = "frame " + frame + " light " + light + " face " + face;
                    if (java.util.Arrays.equals(empty, expected)) {
                        assertArrayEquals(empty, now, what);
                    } else {
                        facesWithCasters++;
                        assertClose(expected, now, what);
                    }
                }
                assertTrue(frame == 2 ? facesWithCasters == 0 : facesWithCasters >= 5, "faces with casters: " + facesWithCasters);
            }
        }
    }

    /** The depth a receiver can ask for: what lies past the light's reach, in the corners of a face, is left out of the plan. */
    private static float[] withinReach(float[] depth, Matrix4f projection) {
        Matrix4f inverse = new Matrix4f(projection).invert();
        float[] out = depth.clone();
        Vector3f p = new Vector3f();
        for (int i = 0; i < out.length; i++) {
            inverse.transformProject((i % SIZE + 0.5f) / SIZE * 2 - 1, (i / SIZE + 0.5f) / SIZE * 2 - 1, depth[i] * 2 - 1, p);
            if (p.length() > 9.45f) out[i] = 1f;
        }
        return out;
    }
}
