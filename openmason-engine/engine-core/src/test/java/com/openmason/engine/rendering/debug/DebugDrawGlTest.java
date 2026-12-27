package com.openmason.engine.rendering.debug;

import com.openmason.engine.diagnostics.GpuMemoryTracker;
import com.openmason.engine.rendering.gl.NativePassCheck;
import com.openmason.engine.rendering.model.draw.ModelDrawPlan;
import com.openmason.engine.rendering.model.draw.ModelGpuMesh;
import com.openmason.engine.rendering.model.draw.ModelRenderer;
import com.openmason.engine.rig.JointPalette;
import org.joml.Matrix4f;
import org.joml.Vector3d;
import org.joml.Vector3f;
import org.junit.jupiter.api.AfterEach;
import org.junit.jupiter.api.BeforeEach;
import org.junit.jupiter.api.Test;
import org.lwjgl.BufferUtils;
import org.lwjgl.opengl.GL;

import java.nio.ByteBuffer;
import java.util.Random;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertNotEquals;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;
import static org.lwjgl.glfw.GLFW.*;
import static org.lwjgl.opengl.GL33.*;

/**
 * Debug draw on real GL (OpenMason #188): its lines cover what GL_LINES of the same width covers, the scene hides them or
 * does not, and a line past the eye stays where it belongs. Opt in with {@code -Dopenmason.model.gl=true}; the state guard
 * is on. The context is a compatibility one: only there does GL draw wide lines to compare with.
 */
class DebugDrawGlTest {

    private static final int SIZE = 256;
    private static final Vector3d ORIGIN = new Vector3d(1e9, 64, -1e9);
    private static final Matrix4f VIEW = new Matrix4f().lookAt(0, 1, 5, 0, 0, 0, 0, 1, 0);
    private static final Matrix4f PROJECTION = new Matrix4f().perspective((float) Math.toRadians(60), 1f, 0.1f, 100f);

    private long window;
    private int framebuffer, color, depth;
    private NativePassCheck nativePasses;
    private DebugDraw debug;

    @BeforeEach
    void createContext() {
        assumeTrue(Boolean.getBoolean("openmason.model.gl"), "opt in with -Dopenmason.model.gl=true");
        assertTrue(glfwInit(), "GLFW display unavailable");
        glfwDefaultWindowHints();
        glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
        window = glfwCreateWindow(16, 16, "Debug draw test", 0, 0);
        assertNotEquals(0, window);
        glfwMakeContextCurrent(window);
        GL.createCapabilities();
        framebuffer = glGenFramebuffers();
        glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
        color = glGenRenderbuffers();
        glBindRenderbuffer(GL_RENDERBUFFER, color);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, SIZE, SIZE);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, color);
        depth = glGenRenderbuffers();
        glBindRenderbuffer(GL_RENDERBUFFER, depth);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, SIZE, SIZE);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, depth);
        glViewport(0, 0, SIZE, SIZE);
        nativePasses = NativePassCheck.start();
        debug = new DebugDraw();
    }

    @AfterEach
    void destroyContext() {
        if (window == 0) return;
        debug.close();
        glDeleteFramebuffers(framebuffer);
        glDeleteRenderbuffers(color);
        glDeleteRenderbuffers(depth);
        int error = glGetError();
        nativePasses.stop();
        GL.setCapabilities(null);
        glfwDestroyWindow(window);
        glfwTerminate();
        window = 0;
        assertEquals(GL_NO_ERROR, error, "GL error during the test");
        nativePasses.assertClean();
    }

    /** Which pixels {@code draws} turns red over a cleared target whose depth is {@code sceneDepth}. */
    private static boolean[] picture(double sceneDepth, Runnable draws) {
        glClearColor(0, 0, 0, 1);
        glClearDepth(sceneDepth);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        draws.run();
        ByteBuffer pixels = BufferUtils.createByteBuffer(SIZE * SIZE * 4);
        glReadPixels(0, 0, SIZE, SIZE, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
        boolean[] lit = new boolean[SIZE * SIZE];
        for (int i = 0; i < lit.length; i++) lit[i] = (pixels.get(i * 4) & 0xFF) > 127;
        return lit;
    }

    private boolean[] drawn(double sceneDepth) {
        return picture(sceneDepth, () -> assertEquals(1, debug.draw(VIEW, PROJECTION, ORIGIN, null)));
    }

    private static int count(boolean[] lit) {
        int n = 0;
        for (boolean b : lit) n += b ? 1 : 0;
        return n;
    }

    /** Pixels of {@code a} with none of {@code b} on them or next to them. */
    private static int strays(boolean[] a, boolean[] b) {
        int strays = 0;
        for (int y = 0; y < SIZE; y++) {
            for (int x = 0; x < SIZE; x++) {
                if (!a[y * SIZE + x]) continue;
                boolean near = false;
                for (int v = Math.max(0, y - 1); v <= Math.min(SIZE - 1, y + 1); v++) {
                    for (int u = Math.max(0, x - 1); u <= Math.min(SIZE - 1, x + 1); u++) near |= b[v * SIZE + u];
                }
                if (!near) strays++;
            }
        }
        return strays;
    }

    @Test
    void linesCoverWhatGlLinesDo() {
        Random random = new Random(188);
        for (float width : new float[] {1, 2, 3}) {
            for (int round = 0; round < 60; round++) {
                float[] ends = new float[6];
                // Some of them start behind the eye.
                for (int i = 0; i < 6; i++) ends[i] = random.nextFloat() * 12 - 6;
                debug.line(ORIGIN.x + ends[0], ORIGIN.y + ends[1], ORIGIN.z + ends[2],
                    ORIGIN.x + ends[3], ORIGIN.y + ends[4], ORIGIN.z + ends[5], DebugStyle.of(1, 0, 0, 1).width(width));
                boolean[] ours = drawn(1);
                debug.advance(0);
                // The doubles keep 1e-7 of a block out there.
                boolean[] gl = picture(1, () -> glLines(ends, width));
                String at = "width " + width + ", line " + java.util.Arrays.toString(ends);
                assertTrue(strays(ours, gl) + strays(gl, ours) <= 2 * width, at);
                assertEquals(count(gl), count(ours), 2 * width + 2, at);
            }
        }
    }

    private static void glLines(float[] ends, float width) {
        glMatrixMode(GL_PROJECTION);
        glLoadMatrixf(new Matrix4f(PROJECTION).mul(VIEW).get(new float[16]));
        glMatrixMode(GL_MODELVIEW);
        glLoadIdentity();
        glColor4f(1, 0, 0, 1);
        glLineWidth(width);
        glBegin(GL_LINES);
        glVertex3f(ends[0], ends[1], ends[2]);
        glVertex3f(ends[3], ends[4], ends[5]);
        glEnd();
        glLineWidth(1);
    }

    @Test
    void theSceneHidesAllButWhatShowsThrough() {
        DebugStyle red = DebugStyle.of(1, 0, 0, 1);
        debug.sphere(ORIGIN.x, ORIGIN.y, ORIGIN.z, 1, red);
        assertTrue(count(drawn(1)) > 100);
        assertEquals(0, count(drawn(0.5)), "behind the scene");
        debug.advance(0);
        debug.sphere(ORIGIN.x, ORIGIN.y, ORIGIN.z, 1, red.seenThrough());
        assertEquals(count(drawn(1)), count(drawn(0.5)));
        assertTrue(count(drawn(0.5)) > 100);
    }

    @Test
    void aPointIsASquareOfItsWidth() {
        debug.point(ORIGIN.x, ORIGIN.y, ORIGIN.z, DebugStyle.of(1, 0, 0, 1).width(8));
        assertEquals(64, count(drawn(1)), 16);
    }

    @Test
    void aWireModelIsHiddenByItsSceneOrNot() {
        ModelRenderer renderer = new ModelRenderer();
        renderer.initialize();
        ModelGpuMesh mesh = new ModelGpuMesh(false, GpuMemoryTracker.Category.OTHER);
        try {
            mesh.upload(new float[] {-1, -1, 0, 1, -1, 0, 0, 1, 0}, new float[6], new int[] {0, 1, 2});
            ModelDrawPlan plan = ModelDrawPlan.materialSorted(new int[] {0, 1, 2}, new int[] {0}).plan();
            JointPalette pose = new JointPalette();
            pose.ensureCapacity(1);
            pose.set(0, new Matrix4f(), new Matrix4f());
            pose.nativeWritten(1);
            int[] lit = new int[2];
            for (boolean through : new boolean[] {false, true}) {
                DebugStyle style = new DebugStyle(1, 0, 0, 1, 1, 0, through);
                renderer.wireframe(debug, mesh, plan, pose, null, ORIGIN, null, style);
                debug.box(ORIGIN.x - 2, ORIGIN.y - 2, ORIGIN.z, ORIGIN.x + 2, ORIGIN.y + 2, ORIGIN.z, DebugStyle.of(0, 0, 1, 1));
                boolean[] open = picture(1, () -> assertEquals(2, debug.draw(VIEW, PROJECTION, ORIGIN, renderer)));
                boolean[] behind = picture(0.5, () -> debug.draw(VIEW, PROJECTION, ORIGIN, renderer));
                assertTrue(count(open) > 100 && count(open) < SIZE * SIZE / 16, "edges, not faces: " + count(open));
                lit[through ? 1 : 0] = count(behind);
                debug.advance(0);
            }
            assertEquals(0, lit[0]);
            assertTrue(lit[1] > 100);
        } finally {
            mesh.close();
            renderer.cleanup();
        }
    }

    @Test
    void aFrustumEndsWhereTheCameraDoes() {
        // Seen from its own eye, a camera's volume lies on the edge of the picture.
        Matrix4f inside = new Matrix4f().perspective((float) Math.toRadians(50), 1f, 1f, 20f).mul(VIEW);
        debug.frustum(inside, ORIGIN, DebugStyle.of(1, 0, 0, 1));
        boolean[] lit = drawn(1);
        Vector3f corner = inside.invert(new Matrix4f()).transformProject(new Vector3f(1, 1, 0.5f));
        Vector3f at = new Matrix4f(PROJECTION).mul(VIEW).transformProject(corner);
        int edge = Math.round((at.x * 0.5f + 0.5f) * SIZE);
        int hits = 0;
        for (int x = edge - 2; x <= edge + 2; x++) hits += lit[SIZE / 2 * SIZE + x] ? 1 : 0;
        assertTrue(hits > 0 && !lit[SIZE / 2 * SIZE + SIZE / 2]);
    }
}
