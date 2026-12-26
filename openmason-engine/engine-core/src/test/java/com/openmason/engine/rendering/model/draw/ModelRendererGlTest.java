package com.openmason.engine.rendering.model.draw;

import com.openmason.engine.entity.model.EntityFace;
import com.openmason.engine.entity.model.EntityGeometry;
import com.openmason.engine.entity.model.EntityPart;
import com.openmason.engine.entity.model.MaterialImage;
import com.openmason.engine.diagnostics.GpuMemoryTracker;
import com.openmason.engine.rendering.lighting.MasonLights;
import com.openmason.engine.rig.CendaRig;
import com.openmason.engine.rig.JointPalette;
import com.openmason.engine.rendering.gl.NativePassCheck;
import org.joml.Matrix4f;
import org.joml.Vector3f;
import org.junit.jupiter.api.AfterEach;
import org.junit.jupiter.api.BeforeEach;
import org.junit.jupiter.api.Test;
import org.lwjgl.BufferUtils;
import org.lwjgl.opengl.GL;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;
import java.nio.ByteBuffer;
import java.util.List;
import java.util.Map;

import static org.junit.jupiter.api.Assertions.assertArrayEquals;
import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertNotEquals;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;
import static org.lwjgl.glfw.GLFW.*;
import static org.lwjgl.opengl.GL33C.*;

/**
 * The native model pass on real GL (OpenMason #184), what the other model GL tests do not reach: many instances of a model
 * look like as many models, a host's shading hook gets each part's look, a mesh without a skin follows a joint a part, and
 * a thumbnail cell leaves the host's state alone. Opt in with {@code -Dopenmason.model.gl=true}; the state guard is on.
 */
class ModelRendererGlTest {

    private static final int SIZE = 128;
    private static final Matrix4f VIEW = new Matrix4f().lookAt(0, 1, 5, 0, 0, 0, 0, 1, 0);
    private static final Matrix4f PROJECTION = new Matrix4f().perspective((float) Math.toRadians(50), 1f, 0.1f, 50f);

    private long window;
    private NativePassCheck nativePasses;
    private ModelRenderer renderer;
    private UploadedModel model;
    private final ThumbnailTarget[] target = new ThumbnailTarget[1];

    @BeforeEach
    void createContext() {
        assumeTrue(Boolean.getBoolean("openmason.model.gl"), "opt in with -Dopenmason.model.gl=true");
        assumeTrue(CendaRig.isAvailable(), "native rig unavailable");
        assertTrue(glfwInit(), "GLFW display unavailable");
        glfwDefaultWindowHints();
        glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
        glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
        glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);
        window = glfwCreateWindow(16, 16, "Model renderer test", 0, 0);
        assertNotEquals(0, window);
        glfwMakeContextCurrent(window);
        GL.createCapabilities();
        nativePasses = NativePassCheck.start();
        // A host with a shading of its own: the look's four numbers as the colour's.
        renderer = new ModelRenderer(new ModelShaderExtension("#define MODEL_HOST_FINISH\n", """
            uniform bool u_showLook;
            vec4 modelFinish(vec3 lit, vec4 albedo, vec3 worldPos) {
                return u_showLook ? u_partLook : vec4(modelFog(lit, worldPos), albedo.a);
            }
            """, 5));
        renderer.initialize();
        model = UploadedModel.upload(twoBoxes());
        target[0] = new ThumbnailTarget();
    }

    @AfterEach
    void destroyContext() {
        if (window == 0) return;
        target[0].close();
        model.close();
        renderer.cleanup();
        MasonLights.Block.shared().close();
        int error = glGetError();
        nativePasses.stop();
        GL.setCapabilities(null);
        glfwDestroyWindow(window);
        glfwTerminate();
        window = 0;
        assertEquals(GL_NO_ERROR, error, "GL error during the test");
        nativePasses.assertClean();
    }

    /** Two parts, a red box on the left and a blue one on the right. */
    private static EntityGeometry twoBoxes() {
        float[] v = new float[48];
        int[] idx = new int[72];
        int[] box = {4, 5, 7, 4, 7, 6, 1, 0, 2, 1, 2, 3, 0, 4, 6, 0, 6, 2, 5, 1, 3, 5, 3, 7, 6, 7, 3, 6, 3, 2, 0, 1, 5, 0, 5, 4};
        for (int p = 0; p < 2; p++) {
            for (int c = 0; c < 8; c++) {
                v[(p * 8 + c) * 3] = (c & 1) * 0.6f - 0.3f + (p == 0 ? -0.5f : 0.5f);
                v[(p * 8 + c) * 3 + 1] = (c >> 1 & 1) * 0.6f - 0.3f;
                v[(p * 8 + c) * 3 + 2] = (c >> 2 & 1) * 0.6f - 0.3f;
            }
            for (int i = 0; i < 36; i++) idx[p * 36 + i] = p * 8 + box[i];
        }
        List<EntityPart> parts = List.of(part("left", new EntityFace(0, 1, 0, 36)), part("right", new EntityFace(1, 2, 36, 36)));
        return new EntityGeometry(v, new float[32], idx, parts, Map.of(1, new MaterialImage(1, 1, new byte[] {-1, 20, 20, -1}),
            2, new MaterialImage(1, 1, new byte[] {20, 20, -1, -1})), 0f, List.of());
    }

    private static EntityPart part(String name, EntityFace face) {
        return new EntityPart(name, name, null, new Vector3f(), new Vector3f(), new Vector3f(), new Vector3f(1), List.of(face));
    }

    private static JointPalette posed(Matrix4f left, Matrix4f right) {
        JointPalette pose = new JointPalette();
        pose.ensureCapacity(2);
        pose.set(0, left, left);
        pose.set(1, right, right);
        pose.nativeWritten(2);
        return pose;
    }

    private static ModelLighting light(float sky, float glow) {
        return new ModelLighting(0.8f, new Vector3f(0.3f, 0.8f, 0.5f).normalize(), sky, glow, false, new Vector3f(), new Vector3f(1));
    }

    private byte[] picture(Runnable draws) {
        ByteBuffer pixels = BufferUtils.createByteBuffer(SIZE * SIZE * 4);
        target[0].draw(SIZE, SIZE, () -> {
            draws.run();
            glReadPixels(0, 0, SIZE, SIZE, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
        });
        byte[] out = new byte[SIZE * SIZE * 4];
        pixels.get(out);
        return out;
    }

    private static int covered(byte[] picture) {
        int n = 0;
        for (int i = 3; i < picture.length; i += 4) if (picture[i] != 0) n++;
        return n;
    }

    @Test
    void instancesLookLikeAsManyModels() {
        int count = 9;
        JointPalette[] poses = new JointPalette[count];
        float[] lights = new float[count * 2];
        for (int i = 0; i < count; i++) {
            Matrix4f at = new Matrix4f().translate(i % 3 - 1f, i / 3 * 0.7f - 0.7f, -i * 0.2f).rotateY(i).scale(0.5f);
            poses[i] = posed(at, new Matrix4f(at).rotateX(i * 0.3f));
            lights[i * 2] = i / 9f;
            lights[i * 2 + 1] = i % 2 * 0.4f;
        }
        byte[] alone = picture(() -> {
            for (int i = 0; i < count; i++) {
                renderer.drawLit(model.mesh(), model.plan(), model, poses[i], VIEW, PROJECTION, light(lights[i * 2], lights[i * 2 + 1]),
                    null);
            }
        });
        assertTrue(covered(alone) > SIZE * SIZE / 25, "the models are in the picture");
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment joints = arena.allocate(ValueLayout.JAVA_FLOAT, count * 32L);
            for (int i = 0; i < count; i++) MemorySegment.copy(poses[i].nativeSkin(), 0, joints, i * 128L, 128);
            assertArrayEquals(alone, picture(() -> renderer.drawInstances(model.mesh(), model.plan(), model, joints, 2, count,
                lights, VIEW, PROJECTION, light(1, 0), null)));
        }
    }

    /** A crowd that outgrows every buffer, from arrays larger than it needs. */
    @Test
    void thousandsOfInstancesDraw() {
        int count = 9000;
        float[] lights = new float[count * 5];
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment joints = arena.allocate(ValueLayout.JAVA_FLOAT, count * 32L + 100);
            float[] m = new float[16];
            for (int i = 0; i < count; i++) {
                new Matrix4f().translation((i % 100 - 50) * 0.04f, (i / 100 - 45) * 0.045f, i * 5e-5f).scale(0.03f).get(m);
                for (int joint = 0; joint < 2; joint++) {
                    MemorySegment.copy(m, 0, joints, ValueLayout.JAVA_FLOAT, i * 128L + joint * 64L, 16);
                }
                lights[i * 2] = 1f;
            }
            byte[] crowd = picture(() -> renderer.drawInstances(model.mesh(), model.plan(), model, joints, 2, count, lights, VIEW,
                PROJECTION, light(1, 0), null));
            assertTrue(covered(crowd) > SIZE * SIZE / 6, "the crowd is in the picture: " + covered(crowd));
            // A thousand at a time fit the pose buffer in one piece, all of them do not.
            assertArrayEquals(crowd, picture(() -> {
                for (int from = 0; from < count; from += 1000) {
                    renderer.drawInstances(model.mesh(), model.plan(), model, joints.asSlice(from * 128L), 2, 1000, lights, VIEW,
                        PROJECTION, light(1, 0), null);
                }
            }));
        }
    }

    @Test
    void aHostShadesEachPartByItsLook() {
        JointPalette rest = posed(new Matrix4f(), new Matrix4f());
        float[] looks = {0.2f, 0.4f, 0.6f, 1f, 1f, 0f, 0f, 1f};
        byte[] px = picture(() -> renderer.drawLit(model.mesh(), model.plan(), model, rest, VIEW, PROJECTION, light(1, 0),
            shader -> shader.setBool("u_showLook", true), new ModelRenderer.Extras(null, null, looks, false)));
        int left = (SIZE / 2 * SIZE + SIZE * 3 / 8) * 4, right = (SIZE / 2 * SIZE + SIZE * 5 / 8) * 4;
        assertArrayEquals(new int[] {51, 102, 153}, new int[] {px[left] & 255, px[left + 1] & 255, px[left + 2] & 255});
        assertArrayEquals(new int[] {255, 0, 0}, new int[] {px[right] & 255, px[right + 1] & 255, px[right + 2] & 255});

        // See-through: half of it over what is there, and the depth stays free for what comes later.
        float[] half = {0f, 1f, 0f, 0.5f, 0f, 1f, 0f, 0.5f};
        float[] depth = new float[1];
        px = picture(() -> {
            glClearColor(1, 0, 0, 1);
            glClear(GL_COLOR_BUFFER_BIT);
            renderer.drawLit(model.mesh(), model.plan(), model, rest, VIEW, PROJECTION, light(1, 0),
                shader -> shader.setBool("u_showLook", true), new ModelRenderer.Extras(null, null, half, true));
            glReadPixels(SIZE * 3 / 8, SIZE / 2, 1, 1, GL_DEPTH_COMPONENT, GL_FLOAT, depth);
        });
        // Its back faces are behind the front ones: twice half, or once where only one was drawn first.
        assertTrue((px[left] & 255) < 140 && (px[left + 1] & 255) > 115, (px[left] & 255) + " red, " + (px[left + 1] & 255));
        assertEquals(1f, depth[0]);
    }

    @Test
    void aMeshWithoutASkinFollowsAJointAPart() {
        Matrix4f up = new Matrix4f().translate(0, 0.8f, 0), turned = new Matrix4f().rotateY(0.7f);
        JointPalette pose = posed(up, turned);
        byte[] skinned = picture(() -> renderer.drawLit(model.mesh(), model.plan(), model, pose, VIEW, PROJECTION, light(1, 0), null));
        EntityGeometry g = twoBoxes();
        try (ModelGpuMesh rigid = new ModelGpuMesh(false, GpuMemoryTracker.Category.ENTITY_MESH)) {
            rigid.upload(g.vertices(), g.texCoords(), g.indices());
            assertArrayEquals(skinned, picture(() -> renderer.drawLit(rigid, model.plan(), model, pose, VIEW, PROJECTION, light(1, 0),
                null)));
        }
    }

    @Test
    void aThumbnailIsDrawnInItsCellAndNowhereElse() {
        JointPalette rest = posed(new Matrix4f(), new Matrix4f());
        int[] viewport = {3, 4, 50, 60};
        glViewport(3, 4, 50, 60);
        glClearColor(0.25f, 0.5f, 0.75f, 1f);
        glDisable(GL_DEPTH_TEST);
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_ONE);
        for (int cell = 0; cell < 2; cell++) {
            target[0].draw(SIZE, SIZE, cell * SIZE / 2, SIZE / 2, SIZE / 2, SIZE / 2,
                () -> renderer.drawLit(model.mesh(), model.plan(), model, rest, VIEW, PROJECTION, light(1, 0), null));
        }
        assertEquals(0, glGetInteger(GL_DRAW_FRAMEBUFFER_BINDING));
        int[] now = new int[4];
        glGetIntegerv(GL_VIEWPORT, now);
        assertArrayEquals(viewport, now);
        assertTrue(!glIsEnabled(GL_DEPTH_TEST) && glIsEnabled(GL_BLEND) && glGetInteger(GL_BLEND_DST_RGB) == GL_ONE);
        glDisable(GL_BLEND);

        ByteBuffer pixels = BufferUtils.createByteBuffer(SIZE * SIZE * 4);
        glBindTexture(GL_TEXTURE_2D, target[0].texture());
        glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
        glBindTexture(GL_TEXTURE_2D, 0);
        int[] quarter = new int[4];
        for (int i = 0; i < SIZE * SIZE; i++) {
            if (pixels.get(i * 4 + 3) != 0) quarter[i / SIZE / (SIZE / 2) * 2 + i % SIZE / (SIZE / 2)]++;
        }
        assertTrue(quarter[2] > 100, "the first cell kept its picture");
        assertArrayEquals(new int[] {0, 0, quarter[2], quarter[2]}, quarter);
    }
}
