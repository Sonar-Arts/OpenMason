package com.openmason.main.systems.viewport;

import com.openmason.engine.rendering.debug.DebugStyle;
import com.openmason.engine.rendering.shaders.ShaderManager;
import com.openmason.engine.rendering.viewer.ModelViewer;
import com.openmason.engine.rendering.viewer.ViewerFrame;
import com.openmason.engine.rendering.viewer.ViewerPass;
import com.openmason.engine.rendering.viewer.ViewerPassOrder;
import com.openmason.engine.rendering.viewer.ViewerSettings;
import org.junit.jupiter.api.AfterEach;
import org.junit.jupiter.api.BeforeEach;
import org.junit.jupiter.api.Test;
import org.lwjgl.BufferUtils;
import org.lwjgl.opengl.GL;

import java.nio.ByteBuffer;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertFalse;
import static org.junit.jupiter.api.Assertions.assertNotEquals;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;
import static org.lwjgl.glfw.GLFW.*;
import static org.lwjgl.opengl.GL33C.*;

/**
 * A viewer's debug shapes (OpenMason #188) on real GL: what a pass adds shows in that frame only, what others add stays
 * its time, and the gizmo's tier draws over them. Opt in with {@code -Dopenmason.model.gl=true}.
 */
class ViewerDebugDrawGlTest {

    private static final int SIZE = 128;
    private static final DebugStyle RED = DebugStyle.of(1, 0, 0, 1).width(5).seenThrough();

    private long window;
    private ModelViewer viewer;
    private boolean outlined;
    private boolean covered;

    @BeforeEach
    void createContext() {
        assumeTrue(Boolean.getBoolean("openmason.model.gl"), "opt in with -Dopenmason.model.gl=true");
        assertTrue(glfwInit(), "GLFW display unavailable");
        glfwDefaultWindowHints();
        glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
        glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
        glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);
        window = glfwCreateWindow(16, 16, "Viewer debug draw test", 0, 0);
        assertNotEquals(0, window);
        glfwMakeContextCurrent(window);
        GL.createCapabilities();
        ShaderManager shaders = new ShaderManager();
        shaders.initialize();
        viewer = new ModelViewer(shaders, true, new ViewerSettings());
        viewer.initialize(SIZE, SIZE);
        viewer.addPass(pass(ViewerPassOrder.CONTENT, frame -> {
            if (outlined) cross(frame);
        }));
        viewer.addPass(pass(ViewerPassOrder.GIZMO, frame -> {
            if (!covered) return;
            glClearColor(0, 1, 0, 1);
            glClear(GL_COLOR_BUFFER_BIT);
        }));
    }

    @AfterEach
    void destroyContext() {
        if (window == 0) return;
        viewer.close();
        int error = glGetError();
        GL.setCapabilities(null);
        glfwDestroyWindow(window);
        glfwTerminate();
        window = 0;
        assertEquals(GL_NO_ERROR, error);
    }

    private static ViewerPass pass(int order, java.util.function.Consumer<ViewerFrame> draw) {
        return new ViewerPass() {
            @Override
            public int order() {
                return order;
            }

            @Override
            public String name() {
                return "test " + order;
            }

            @Override
            public void render(ViewerFrame frame) {
                draw.accept(frame);
            }
        };
    }

    /** Lines along every axis through the point the camera orbits. */
    private void cross(ViewerFrame frame) {
        var at = viewer.camera().getTarget();
        frame.debug().line(at.x - 5, at.y, at.z, at.x + 5, at.y, at.z, RED);
        frame.debug().line(at.x, at.y - 5, at.z, at.x, at.y + 5, at.z, RED);
        frame.debug().line(at.x, at.y, at.z - 5, at.x, at.y, at.z + 5, RED);
    }

    /** The colour of the picture's middle. */
    private int[] middle() {
        viewer.render(0.5f);
        ByteBuffer pixels = BufferUtils.createByteBuffer(SIZE * SIZE * 4);
        glBindTexture(GL_TEXTURE_2D, viewer.colorTexture());
        glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
        glBindTexture(GL_TEXTURE_2D, 0);
        int at = (SIZE / 2 * SIZE + SIZE / 2) * 4;
        return new int[] {pixels.get(at) & 0xFF, pixels.get(at + 1) & 0xFF};
    }

    private boolean red() {
        int[] c = middle();
        return c[0] > 200 && c[1] < 60;
    }

    @Test
    void shapesShowInTheirFrameAndTheirTime() {
        assertFalse(red());
        outlined = true;
        assertTrue(red());
        outlined = false;
        assertFalse(red(), "a pass's shapes are for one frame");
        var at = viewer.camera().getTarget();
        viewer.debug().point(at.x, at.y, at.z, RED.lasting(1.2f)); // frames are half a second
        assertTrue(red() && red() && red());
        assertFalse(red());
    }

    @Test
    void theGizmoTierDrawsOverThem() {
        outlined = true;
        covered = true;
        assertTrue(!red() && middle()[1] > 200);
    }
}
