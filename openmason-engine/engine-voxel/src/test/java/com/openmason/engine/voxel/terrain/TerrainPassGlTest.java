package com.openmason.engine.voxel.terrain;

import com.openmason.engine.rendering.RenderOrigin;
import com.openmason.engine.rendering.lighting.MasonLights;
import com.openmason.engine.voxel.mms.mmsCore.MmsQuadCodec;
import com.openmason.engine.voxel.mms.mmsCore.MmsSharedQuadIndexBuffer;
import com.openmason.engine.voxel.mms.mmsCore.MmsVertexFormat;
import com.openmason.engine.voxel.terrain.frozen.ChunkRegionRenderer;
import com.openmason.engine.voxel.terrain.frozen.CubeDraw;
import com.openmason.engine.voxel.terrain.frozen.CubeVisibility;
import com.openmason.engine.voxel.terrain.frozen.FrozenNodeRenderer;
import com.openmason.engine.voxel.terrain.frozen.MmsStagingRing;
import com.openmason.engine.voxel.world.BlockFlags;
import com.openmason.engine.voxel.world.CubeLod;
import com.openmason.engine.voxel.world.CubeStream;
import com.openmason.engine.voxel.world.CubeWorld;
import com.openmason.engine.voxel.world.LodMesh;
import com.openmason.engine.voxel.world.StreamBudget;
import com.openmason.engine.voxel.world.StreamCenter;
import com.openmason.engine.voxel.world.StreamEvents;
import com.openmason.engine.vram.VramPolicy;
import org.joml.Matrix4f;
import org.joml.Vector3f;
import org.junit.jupiter.api.AfterEach;
import org.junit.jupiter.api.BeforeEach;
import org.junit.jupiter.api.Test;
import org.lwjgl.opengl.GL;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;
import java.nio.ByteBuffer;
import java.util.ArrayList;
import java.util.List;

import static org.junit.jupiter.api.Assertions.assertArrayEquals;
import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertNotEquals;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;
import static org.lwjgl.glfw.GLFW.*;
import static org.lwjgl.opengl.GL43C.*;

/**
 * The native terrain pass on a real GL context (opt in with {@code -Dopenmason.mms.gl=true}) against the Java renderer it
 * replaced ({@code frozen}): a streamed toy world - cube faces, crosses, water, glass - from a camera that flies and
 * turns, and every picture must be the same, pixel for pixel, whether the CPU culls or the GPU with occlusion. The same
 * for light views, point-shadow faces and the octree LOD's nodes. The state guard is on, and the host leaves junk bound
 * before each native draw: neither side may disturb the other.
 */
class TerrainPassGlTest {

    private static final int W = 480, H = 270;
    private static final short SOLID = (short) (BlockFlags.CUBE | BlockFlags.OPAQUE | BlockFlags.SKY_OPAQUE | BlockFlags.VIS_OPAQUE);
    private static final int WATER = 3, LEAVES = 5, GLASS = 6;
    private static final int RADIUS = 96;

    private static final String VERTEX = """
        #version 330 core
        layout(location = 0) in vec3 position;
        layout(location = 5) in vec4 aOrigin;
        uniform mat4 vp;
        uniform usamplerBuffer quads;
        flat out uint tint;
        invariant gl_Position;
        const vec3 CORNER[24] = vec3[24](
            vec3(0,1,1), vec3(1,1,1), vec3(1,1,0), vec3(0,1,0), vec3(0,0,0), vec3(1,0,0), vec3(1,0,1), vec3(0,0,1),
            vec3(1,0,0), vec3(0,0,0), vec3(0,1,0), vec3(1,1,0), vec3(0,0,1), vec3(1,0,1), vec3(1,1,1), vec3(0,1,1),
            vec3(1,0,1), vec3(1,0,0), vec3(1,1,0), vec3(1,1,1), vec3(0,0,0), vec3(0,0,1), vec3(0,1,1), vec3(0,1,0));
        const int U[6] = int[6](0, 0, 0, 0, 2, 2);
        const int V[6] = int[6](2, 2, 1, 1, 1, 1);
        void main() {
            vec3 p;
            if (aOrigin.w > 0.0) {
                p = position * aOrigin.w;
                tint = uint(int(position.x) * 7 + int(position.z) * 13) + 77u;
            } else {
                uvec4 q = texelFetch(quads, gl_VertexID >> 2);
                int corner = gl_VertexID & 3;
                tint = q.x * 2654435761u ^ q.y * 40503u ^ q.z;
                bool node = aOrigin.w < -3.5;
                int face = int(node ? q.x >> 29u : (q.x >> 26u) & 7u);
                vec3 c = CORNER[face * 4 + corner];
                vec3 size = vec3(1.0);
                if (node) {
                    size = c * 0.0;
                    size[U[face]] = float(q.y & 63u);
                    size[V[face]] = float((q.y >> 6u) & 2047u);
                    p = vec3(float(q.x & 511u) - NODE_XZ, float((q.x >> 18u) & 2047u) - NODE_Y, float((q.x >> 9u) & 511u) - NODE_XZ);
                    p = (p + c * size) * exp2(-aOrigin.w - 4.0);
                } else {
                    bool water = aOrigin.w < -2.5;
                    size[U[face]] = water ? 1.0 : float((q.y >> 25u) & 31u) + 1.0;
                    size[V[face]] = water ? 1.0 : float((q.y & 15u) | ((q.y >> 26u) & 16u)) + 1.0;
                    p = vec3(float(q.x & 255u), float((q.x >> 8u) & 1023u), float((q.x >> 18u) & 255u)) + c * size;
                }
            }
            gl_Position = vp * vec4(aOrigin.xyz + p, 1.0);
        }
        """;
    private static final String FRAGMENT = """
        #version 330 core
        flat in uint tint;
        uniform float fade;
        out vec4 color;
        void main() {
            ivec2 at = ivec2(gl_FragCoord.xy) & 3;
            if (fade < 1.0 && float(at.x + at.y * 4) + 0.5 > fade * 16.0) discard;
            color = vec4(float(tint & 255u), float((tint >> 8u) & 255u), float((tint >> 16u) & 255u), 128.0) / 255.0;
        }
        """;

    private long window;
    private NativePassCheck nativePasses;
    private int program, depthProgram, atMatrix, atFade;
    private int framebuffer;
    private int junkSampler, junkBuffer, junkArray;
    private final Matrix4f viewProjection = new Matrix4f();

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
        window = glfwCreateWindow(16, 16, "terrain pass test", 0, 0);
        assertNotEquals(0, window);
        glfwMakeContextCurrent(window);
        GL.createCapabilities();
        RenderOrigin.reset();
        nativePasses = NativePassCheck.start();

        framebuffer = glGenFramebuffers();
        glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
        int color = glGenRenderbuffers(), depth = glGenRenderbuffers();
        glBindRenderbuffer(GL_RENDERBUFFER, color);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, W, H);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, color);
        glBindRenderbuffer(GL_RENDERBUFFER, depth);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT32F, W, H);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, depth);
        assertEquals(GL_FRAMEBUFFER_COMPLETE, glCheckFramebufferStatus(GL_FRAMEBUFFER));
        glViewport(0, 0, W, H);
        glEnable(GL_DEPTH_TEST);

        depthProgram = link("#version 330 core\nvoid main() { }\n");
        glUseProgram(depthProgram);
        glUniform1i(glGetUniformLocation(depthProgram, "quads"), MmsQuadCodec.QUAD_TEXTURE_UNIT);
        program = link(FRAGMENT);
        glUseProgram(program);
        atMatrix = glGetUniformLocation(program, "vp");
        atFade = glGetUniformLocation(program, "fade");
        glUniform1i(glGetUniformLocation(program, "quads"), MmsQuadCodec.QUAD_TEXTURE_UNIT);
        glUniform1f(atFade, 1f);
        // What a host might leave lying around.
        junkSampler = glGenSamplers();
        glSamplerParameteri(junkSampler, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        junkBuffer = glGenBuffers();
        junkArray = glGenVertexArrays();
    }

    private static String nodeYBias() {
        // Decoded once through the codec, so the shader and the records agree.
        return (-com.openmason.engine.voxel.mms.mmsCore.MmsLodQuadCodec.nodeY(0)) + ".0";
    }

    private static int link(String fragment) {
        int linked = glCreateProgram();
        attach(linked, GL_VERTEX_SHADER, VERTEX.replace("NODE_XZ", "8.0").replace("NODE_Y", nodeYBias()));
        attach(linked, GL_FRAGMENT_SHADER, fragment);
        glLinkProgram(linked);
        assertEquals(GL_TRUE, glGetProgrami(linked, GL_LINK_STATUS), glGetProgramInfoLog(linked));
        return linked;
    }

    private static void attach(int program, int type, String source) {
        int s = glCreateShader(type);
        glShaderSource(s, source);
        glCompileShader(s);
        assertEquals(GL_TRUE, glGetShaderi(s, GL_COMPILE_STATUS), glGetShaderInfoLog(s));
        glAttachShader(program, s);
        glDeleteShader(s);
    }

    @AfterEach
    void destroyContext() {
        if (window == 0) return;
        MmsStagingRing ring = MmsStagingRing.sharedInstance();
        if (ring != null) ring.close();
        MmsSharedQuadIndexBuffer.invalidate();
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

    /** A settled toy world whose meshes went to the old renderer and to the native ones alike. */
    private final class Scene implements AutoCloseable {
        final MemorySegment generator = CubeStream.createTestGenerator(7);
        final CubeWorld world = CubeWorld.createForGenerator(-384, 640, 0, generator);
        final CubeStream stream;
        final ChunkRegionRenderer old = new ChunkRegionRenderer(false);
        final MasonTerrain terrain = MasonTerrain.create();
        final TerrainCubes cpu = cubes(false), gpu = cubes(true);

        Scene() throws InterruptedException {
            world.setBlockTable(new short[] {0, SOLID, SOLID, (short) (BlockFlags.TRANSLUCENT | BlockFlags.TRANSPARENT), SOLID,
                (short) BlockFlags.TRANSPARENT, (short) (BlockFlags.CUBE | BlockFlags.TRANSLUCENT | BlockFlags.TRANSPARENT)});
            world.defineLayer(0, CubeWorld.LAYER_SAVED | CubeWorld.LAYER_NETWORK);
            world.setFluid(0, WATER, new float[] {0.875f, 0.75f, 0.65f, 0.5f, 0.4f, 0.3f, 0.2f, 0.1f});
            List<CubeWorld.ModelQuad> cross = new ArrayList<>();
            float[] uv = {0, 0, 1, 0, 1, 1, 0, 1};
            cross.add(new CubeWorld.ModelQuad(new float[] {0, 0, 0, 1, 0, 1, 1, 1, 1, 0, 1, 0}, uv, new float[] {0, 1, 0}, 5, 6, 0));
            cross.add(new CubeWorld.ModelQuad(new float[] {1, 0, 0, 0, 0, 1, 0, 1, 1, 1, 1, 0}, uv, new float[] {0, 1, 0}, 5, 6, 0));
            world.defineModel(1, cross);
            world.bindBlockModel(LEAVES, -1, 0, 1);
            stream = CubeStream.create(world, null, generator, 4, CubeStream.MESH_SMOOTH_LIGHTING | CubeStream.MESH_GREEDY);
            stream.setCenters(StreamCenter.of(8, 20, 8, RADIUS, 32));
            settle();
            for (int i = 0; i < 40; i++) {  // glass walls to look through
                for (int y = 0; y < 6; y++) world.set(-20 + i, world.surfaceY(-20 + i, 30) + 1 + y, 30, GLASS);
            }
            settle();
        }

        private TerrainCubes cubes(boolean gpuCull) {
            return terrain.createCubes(new TerrainCubes.Settings(-12, 20, 5f, 0.25f, gpuCull, true, true, 4096));
        }

        void settle() throws InterruptedException {
            long end = System.currentTimeMillis() + 30_000;
            for (int quiet = 0; quiet < 40 && System.currentTimeMillis() < end; ) {
                StreamEvents ev = stream.tick(StreamBudget.UNLIMITED);
                for (int i = 0; i < ev.count(); i++) {
                    long cx = ev.cx(i), cy = ev.cy(i), cz = ev.cz(i);
                    switch (ev.type(i)) {
                        case CubeStream.EV_REMESHED -> {
                            var mesh = stream.mesh(ev.mesh(i));
                            boolean held = old.accept(mesh, false) != null;
                            assertEquals(held, cpu.accept(mesh, false));
                            assertEquals(held, gpu.accept(mesh, false));
                        }
                        case CubeStream.EV_COLUMN_READY, CubeStream.EV_COLUMN_UNREADY -> {
                            boolean ready = ev.type(i) == CubeStream.EV_COLUMN_READY;
                            old.setColumnReady(cx, cz, ready);
                            cpu.setReady(cx, cz, ready);
                            gpu.setReady(cx, cz, ready);
                        }
                        default -> { }
                    }
                }
                quiet = ev.count() == 0 && stream.stats().workIdle() ? quiet + 1 : 0;
                Thread.sleep(1);
            }
        }

        @Override
        public void close() {
            old.reset();
            cpu.close();
            gpu.close();
            terrain.close();
            stream.close();
            world.close();
            CubeStream.destroyTestGenerator(generator);
        }
    }

    private void look(Vector3f eye, float yaw, float pitch) {
        RenderOrigin.update(eye.x, eye.y, eye.z);
        Vector3f at = RenderOrigin.relative((double) eye.x, eye.y, eye.z, new Vector3f());
        Vector3f to = new Vector3f((float) (Math.cos(yaw) * Math.cos(pitch)), (float) Math.sin(pitch),
            (float) (Math.sin(yaw) * Math.cos(pitch)));
        viewProjection.setPerspective((float) Math.toRadians(75), (float) W / H, 0.1f, 1000f)
            .lookAt(at, new Vector3f(at).add(to), new Vector3f(0, 1, 0));
    }

    /** What a target holds: colour (RGBA) and depth. */
    private record Picture(int[] color, float[] depth) {
        double covered() {
            int n = 0;
            for (int c : color) if (c != 0) n++;
            return n / (double) color.length;
        }
    }

    /** Draws into a target, cleared first or not, and reads it back. */
    private Picture picture(Matrix4f matrix, boolean clear, Runnable draws) {
        glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
        if (clear) glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glUseProgram(depthProgram);
        glUniformMatrix4fv(glGetUniformLocation(depthProgram, "vp"), false, matrix.get(new float[16]));
        glUseProgram(program);
        glUniformMatrix4fv(atMatrix, false, matrix.get(new float[16]));
        draws.run();
        int[] color = new int[W * H];
        float[] depth = new float[W * H];
        glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, color);
        glReadPixels(0, 0, W, H, GL_DEPTH_COMPONENT, GL_FLOAT, depth);
        return new Picture(color, depth);
    }

    /**
     * The same picture: every depth bit for bit. Where two faces share an edge at the very same depth the one drawn first
     * shows, and the native pass draws the nearest region first, so a handful of pixels may differ in colour.
     */
    private static void assertSame(Picture expected, Picture now, String what) {
        assertArrayEquals(expected.depth, now.depth, what + ": depth");
        int other = 0;
        for (int i = 0; i < expected.color.length; i++) if (expected.color[i] != now.color[i]) other++;
        assertTrue(other <= W * H / 5000, what + ": " + other + " pixels of another colour");
    }

    /** A native draw among a host's leftovers. */
    private Runnable amongJunk(Runnable draw) {
        return () -> {
            glBindSampler(MmsQuadCodec.QUAD_TEXTURE_UNIT, junkSampler);
            glBindSampler(1, junkSampler);
            glBindVertexArray(junkArray);
            glBindBuffer(GL_ARRAY_BUFFER, junkBuffer);
            glBindBuffer(GL_COPY_WRITE_BUFFER, junkBuffer);
            glActiveTexture(GL_TEXTURE5);
            draw.run();
            assertEquals(program, glGetInteger(GL_CURRENT_PROGRAM), "the host's program stays bound");
            assertEquals(junkSampler, sampler(1), "and its samplers");
            glBindSampler(MmsQuadCodec.QUAD_TEXTURE_UNIT, 0);
            glBindSampler(1, 0);
        };
    }

    private static int sampler(int unit) {
        glActiveTexture(GL_TEXTURE0 + unit);
        int bound = glGetInteger(GL_SAMPLER_BINDING);
        glActiveTexture(GL_TEXTURE0);
        return bound;
    }

    // ---- the tests ----

    @Test
    void everyPassDrawsWhatTheJavaRendererDrew() throws InterruptedException {
        try (Scene scene = new Scene()) {
            CubeVisibility visibility = new CubeVisibility();
            double solidSeen = 0;
            int waterFrames = 0, glassFrames = 0, hidden = 0;
            for (int f = 0; f < 60; f++) {
                // A flight through and over the terrain, across render-origin steps, turning quickly.
                Vector3f eye = new Vector3f(-70 + f * 2.5f, 14 + 12 * (float) Math.sin(f * 0.3), 10 + 25 * (float) Math.sin(f * 0.17));
                look(eye, f * 0.21f, -0.25f + 0.3f * (float) Math.sin(f * 0.7));
                boolean handover = f % 20 >= 10;
                if (f == 25) {
                    for (long cz = -1; cz <= 1; cz++) {
                        scene.old.setColumnReady(0, cz, false);
                        scene.cpu.setReady(0, cz, false);
                        scene.gpu.setReady(0, cz, false);
                    }
                }
                scene.old.setHandover(handover);
                visibility.update(scene.world, scene.old, viewProjection, eye.x, eye.y, eye.z, RADIUS);
                scene.old.prepareCameraPass(visibility.walkFrame());
                Picture solid = picture(viewProjection, true, () -> scene.old.drawCameraSolid(viewProjection));
                Picture water = picture(viewProjection, false,
                    () -> scene.old.drawCubes(visibility.waterBackToFront(), ChunkRegionRenderer.LAYER_WATER));
                glEnable(GL_BLEND);
                glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
                Picture glass = picture(viewProjection, false,
                    () -> scene.old.drawCubes(visibility.translucentBackToFront(), ChunkRegionRenderer.LAYER_TRANSLUCENT));
                glDisable(GL_BLEND);
                solidSeen += solid.covered();
                waterFrames += visibility.waterBackToFront().isEmpty() ? 0 : 1;
                glassFrames += visibility.translucentBackToFront().isEmpty() ? 0 : 1;

                for (TerrainCubes cubes : List.of(scene.cpu, scene.gpu)) {
                    String what = "frame " + f + (cubes == scene.gpu ? " (GPU)" : " (CPU)");
                    cubes.beginFrame();
                    hidden += cubes.stats().occluded();
                    cubes.setHandover(handover);
                    TerrainCubes.Visible seen = cubes.view(scene.world, viewProjection, eye.x, eye.y, eye.z, RADIUS);
                    assertEquals(visibility.walkActive(), seen.walked(), what);
                    assertEquals(visibility.visible().size(), seen.cubes(), what);
                    assertEquals(visibility.missingTotal(), seen.missingTotal(), what);
                    assertEquals(visibility.missingCount(), seen.missing(), what);
                    assertEquals(visibility.walkRadius(), seen.walkRadius(), what);
                    assertEquals(visibility.waterBackToFront().size(), seen.water(), what);
                    assertEquals(visibility.translucentBackToFront().size(), seen.translucent(), what);
                    assertSame(solid, picture(viewProjection, true, amongJunk(f % 2 == 0 ? cubes::drawCamera
                        : () -> cubes.drawCamera(depthProgram))), what + (f % 2 == 0 ? ": solid" : ": solid, depth first"));
                    assertTrue(glGetBoolean(GL_DEPTH_WRITEMASK) && glGetInteger(GL_DEPTH_FUNC) == GL_LESS, what);
                    assertSame(water, picture(viewProjection, false, amongJunk(cubes::drawWater)), what + ": water");
                    glEnable(GL_BLEND);
                    assertSame(glass, picture(viewProjection, false, amongJunk(cubes::drawTranslucent)), what + ": glass");
                    glDisable(GL_BLEND);
                }
            }
            assertTrue(solidSeen / 60 > 0.3, "the camera must look at terrain: " + solidSeen / 60);
            assertTrue(waterFrames > 5 && glassFrames > 5, waterFrames + " frames with water, " + glassFrames + " with glass");
            scene.gpu.beginFrame();
            TerrainCubes.Stats gpu = scene.gpu.stats(), cpu = scene.cpu.stats();
            assertEquals(1, gpu.gpuCull());
            assertTrue(gpu.occlusion() && gpu.gpuDraws() > 0 && gpu.draws() < gpu.gpuDraws() + 10, gpu.toString());
            assertTrue(hidden > 0, "occlusion never hid a mesh");
            assertEquals(0, cpu.gpuCull());
            for (int layer = 0; layer < 4; layer++) {
                assertEquals(scene.old.layerMeshes(layer), cpu.layerMeshes()[layer]);
                assertTrue(cpu.layerMeshes()[layer] > 0, "every layer has meshes: " + layer);
            }
        }
    }

    @Test
    void lightsSeeWhatTheySawBefore() throws InterruptedException {
        try (Scene scene = new Scene()) {
            Matrix4f light = new Matrix4f();
            for (int f = 0; f < 12; f++) {
                RenderOrigin.update(f * 30 - 100, 20, 8);
                Vector3f center = RenderOrigin.relative((double) (f * 12 - 60), 10, 8, new Vector3f());
                light.setOrtho(-60, 60, -40, 40, 1, 300)
                    .lookAt(new Vector3f(center).add(60, 100, 20 + f * 5), center, new Vector3f(0, 1, 0));
                scene.old.prepareShadowPass();
                Picture expected = picture(light, true, () -> scene.old.drawSolid(light));
                assertTrue(expected.covered() > 0.2);
                assertSame(expected, picture(light, true, amongJunk(() -> scene.cpu.drawLight(light))), "CPU " + f);
                assertSame(expected, picture(light, true, amongJunk(() -> scene.gpu.drawLight(light))), "GPU " + f);
            }

            // Point-light faces: the same cubes in the plan, the same terrain in each face.
            MasonLights.PointShadowSettings d = MasonLights.PointShadowSettings.defaults();
            MasonLights.PointShadowSettings settings = new MasonLights.PointShadowSettings(d.capacity(), 64, 20f, d.nearPlane(),
                32f, 1f, 1f);
            try (MasonLights.PointShadows then = MasonLights.PointShadows.create(settings);
                 MasonLights.PointShadows now = MasonLights.PointShadows.create(settings)) {
                RenderOrigin.update(8, 20, 8);
                long top = scene.world.surfaceY(8, 8);
                float[] at = {8.5f - RenderOrigin.blockX(), top + 3 - RenderOrigin.blockY(), 8.5f - RenderOrigin.blockZ()};
                List<CubeDraw> drawable = new ArrayList<>();
                for (CubeDraw c : scene.old.cubes()) {
                    if (c.hasSolid() && scene.old.isDrawable(c)) drawable.add(c);
                }
                for (CubeDraw c : drawable) then.addCube(c.identity, c.minBlockX(), c.minBlockY(), c.minBlockZ());
                then.plan(RenderOrigin.blockX(), RenderOrigin.blockY(), RenderOrigin.blockZ(), at, 1);
                scene.gpu.planShadows(now, at, 1);
                int drawn = 0;
                for (int face = 0; face < MasonLights.SHADOW_FACES; face++) {
                    MasonLights.View plan = then.view(0, face);
                    List<CubeDraw> cubes = new ArrayList<>();
                    for (int i = 0; i < plan.cubeCount(); i++) cubes.add(drawable.get(plan.cube(i)));
                    Matrix4f matrix = new Matrix4f(plan.viewProjection());
                    assertEquals(cubes.size(), now.view(0, face).cubeCount());
                    Picture expected = picture(matrix, true, () -> scene.old.drawCubes(cubes, ChunkRegionRenderer.LAYER_ATLAS));
                    int f = face;
                    assertSame(expected, picture(matrix, true, amongJunk(() -> scene.gpu.drawShadow(now, 0, f))),
                        "face " + face);
                    drawn += expected.covered() > 0 ? 1 : 0;
                }
                assertTrue(drawn >= 4, "only " + drawn + " faces see terrain");
            }
        }
    }

    @Test
    void nodesDrawWhatTheyDrewOneByOne() throws InterruptedException {
        try (Scene scene = new Scene(); CubeLod lod = CubeLod.create(scene.world, null, null, CubeLod.Config.of(3, 1));
             TerrainNodes nodes = scene.terrain.createNodes(1f, 0.5f)) {
            FrozenNodeRenderer old = new FrozenNodeRenderer();
            int shown = 0;
            for (int level = 1; level <= 2; level++) {   // the finer nodes to the west, the coarser to the east
                for (long x = level == 1 ? -2 : 0; x < (level == 1 ? 0 : 1); x++) {
                    for (long y = -1; y <= 0; y++) {
                        for (long z = level == 1 ? -2 : -1; z < (level == 1 ? 2 : 1); z++) {
                            LodMesh mesh = lod.buildMesh(level, x, y, z);
                            if (mesh.isEmpty()) continue;
                            boolean fading = shown++ % 3 == 0;
                            old.show(mesh, fading ? 0.25f : 1f);
                            nodes.show(mesh, !fading);
                        }
                    }
                }
            }
            assertTrue(shown > 8, shown + " nodes");
            boolean moved = false;
            for (int f = 0; f < 12; f++) {
                Vector3f eye = new Vector3f(-60 + f * 12, 30, 20);
                look(eye, f * 0.5f, -0.4f);
                // The first view brings the fades to a quarter; they stay there.
                assertEquals(old.view(viewProjection), nodes.view(viewProjection, moved ? 0f : 0.25f, true), "frame " + f);
                moved = true;
                for (TerrainNodes.Layer layer : TerrainNodes.Layer.values()) {
                    Picture expected = picture(viewProjection, true, () -> old.draw(layer == TerrainNodes.Layer.WATER, atFade));
                    Picture now = picture(viewProjection, true, amongJunk(() -> {
                        nodes.drawSolid(layer);
                        nodes.drawFading(layer, atFade);
                    }));
                    assertSame(expected, now, "frame " + f + " " + layer);
                    if (layer == TerrainNodes.Layer.TERRAIN) assertTrue(expected.covered() > 0.02, "frame " + f);
                }
                TerrainNodes.Stats stats = nodes.stats();
                assertTrue(stats.draws() < stats.drawn() + 4, "solid nodes share a draw: " + stats);
            }
            old.delete();
        }
    }

    /** Plain buffers: reading back from two sparse ones corrupts the heap in NVIDIA's 620.85 driver. */
    @Test
    void meshesLandByteForByteWithIndicesOfTheirOwn() {
        landsByteForByte(true);
        landsByteForByte(false);
    }

    private static void landsByteForByte(boolean staging) {
        try (MasonTerrain terrain = MasonTerrain.create(false, staging);
             TerrainMeshes meshes = terrain.createMeshes(MmsVertexFormat.COMPACT20, VramPolicy.Pool.CUBE_STAMP);
             Arena arena = Arena.ofConfined()) {
            List<TerrainMeshes.Mesh> placed = new ArrayList<>();
            List<MemorySegment[]> sent = new ArrayList<>();
            for (int k = 0; k < 60; k++) {   // through several growths
                int vertices = 400 + k * 37, indices = vertices * 3 / 2 / 2 * 2;
                MemorySegment v = arena.allocate(vertices * 20L), i = arena.allocate(indices * 2L);
                for (int w = 0; w < vertices * 5; w++) v.setAtIndex(ValueLayout.JAVA_INT, w, w * 31 + k);
                for (int w = 0; w < indices; w++) i.setAtIndex(ValueLayout.JAVA_SHORT, w, (short) (w * 7 + k));
                placed.add(meshes.add(0, 0, 0, 0, 0, 0, v, vertices, i, indices));
                sent.add(new MemorySegment[] {v, i});
                if (k % 5 == 4) placed.get(k - 2).close();
            }
            for (int k = 0; k < placed.size(); k++) {
                if (!placed.get(k).isLive()) continue;
                long[] at = placed.get(k).info();
                assertArrayEquals(sent.get(k)[0].toArray(ValueLayout.JAVA_BYTE), read((int) at[2], at[0] * 20, sent.get(k)[0].byteSize()));
                assertArrayEquals(sent.get(k)[1].toArray(ValueLayout.JAVA_BYTE), read((int) at[3], at[1] * 2, sent.get(k)[1].byteSize()));
            }
            assertTrue(terrain.meshBytes() > 0);
        }
    }

    private static byte[] read(int buffer, long offset, long length) {
        ByteBuffer out = ByteBuffer.allocateDirect((int) length);
        glBindBuffer(GL_COPY_READ_BUFFER, buffer);
        glGetBufferSubData(GL_COPY_READ_BUFFER, offset, out);
        glBindBuffer(GL_COPY_READ_BUFFER, 0);
        byte[] bytes = new byte[(int) length];
        out.get(bytes);
        return bytes;
    }
}
