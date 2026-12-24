package com.openmason.engine.rendering.frame;

import com.openmason.engine.rendering.CendaRender;
import com.openmason.engine.rendering.gl.NativePassCheck;
import com.openmason.engine.rendering.postfx.RenderTarget;
import org.junit.jupiter.api.AfterEach;
import org.junit.jupiter.api.BeforeEach;
import org.junit.jupiter.api.Test;
import org.lwjgl.opengl.GL;

import java.util.ArrayList;
import java.util.List;

import static org.junit.jupiter.api.Assertions.assertArrayEquals;
import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertFalse;
import static org.junit.jupiter.api.Assertions.assertNotEquals;
import static org.junit.jupiter.api.Assertions.assertSame;
import static org.junit.jupiter.api.Assertions.assertThrows;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;
import static org.lwjgl.glfw.GLFW.*;
import static org.lwjgl.opengl.GL33.*;

/**
 * The frame graph on a real context (OpenMason #132): the copies hold the scene as it was when the pass asked, one
 * copy serves every pass until the scene changes, passes start from the baseline, and a pass that throws leaves a
 * graph that still runs. Needs a display: opt in with {@code -Dopenmason.frame.gl=true}.
 */
class FrameGraphGlTest {

    private static final int W = 32, H = 16;
    private static final int BOTH = FrameGraph.DEPTH | FrameGraph.COLOR;

    private long window;
    private NativePassCheck nativePasses;
    private RenderTarget scene;
    private FrameGraph graph;

    @BeforeEach
    void createContext() {
        assumeTrue(Boolean.getBoolean("openmason.frame.gl"), "opt in with -Dopenmason.frame.gl=true");
        assumeTrue(FrameGraph.isAvailable(), FrameGraph.unavailableReason());
        assertTrue(glfwInit(), "GLFW display unavailable");
        glfwDefaultWindowHints();
        glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
        glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
        glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);
        window = glfwCreateWindow(W, H, "Frame graph test", 0, 0);
        assertNotEquals(0, window);
        glfwMakeContextCurrent(window);
        GL.createCapabilities();
        nativePasses = NativePassCheck.start();
        scene = new RenderTarget(W, H, true, GL_R11F_G11F_B10F);
        graph = new FrameGraph();
    }

    @AfterEach
    void destroyContext() {
        if (window == 0) return;
        if (graph != null) graph.close();
        if (scene != null) scene.cleanup();
        assertEquals(GL_NO_ERROR, glGetError());
        nativePasses.stop();
        glfwDestroyWindow(window);
        window = 0;
        nativePasses.assertNothingLeft();
    }

    private static void fill(float color, double depth) {
        glClearColor(color, color, color, 1f);
        glClearDepth(depth);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    }

    private static float texel(int texture, int format) {
        assertNotEquals(0, texture);
        glBindTexture(GL_TEXTURE_2D, texture);
        assertEquals(W, glGetTexLevelParameteri(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH));
        assertEquals(H, glGetTexLevelParameteri(GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT));
        float[] texels = new float[W * H];
        glGetTexImage(GL_TEXTURE_2D, 0, format, GL_FLOAT, texels);
        glBindTexture(GL_TEXTURE_2D, 0);
        for (float t : texels) assertEquals(texels[0], t);
        return texels[0];
    }

    private void render() {
        graph.render(scene.getFboId(), 0, 0, W, H);
    }

    @Test
    void aCopyIsTheSceneAsThePassFoundItAndIsSharedUntilItChanges() {
        int[] textures = new int[3];
        boolean[] glassDraws = {false};
        graph.add("opaque", 0, BOTH, p -> fill(0.25f, 0.5));
        graph.add("smoke", FrameGraph.DEPTH, FrameGraph.COLOR, p -> {
            textures[0] = p.sceneDepth();
            assertEquals(0.5f, texel(textures[0], GL_DEPTH_COMPONENT), 1e-6f);
        });
        graph.add("glass", 0, BOTH, p -> {
            if (glassDraws[0]) fill(0.75f, 0.25);
            else p.wrote(FrameGraph.NONE);
        });
        graph.add("water", BOTH, BOTH, p -> {
            textures[1] = p.sceneDepth();
            textures[2] = p.sceneColor();
            assertEquals(glassDraws[0] ? 0.25f : 0.5f, texel(textures[1], GL_DEPTH_COMPONENT), 1e-6f);
            assertEquals(glassDraws[0] ? 0.75f : 0.25f, texel(textures[2], GL_RED), 1e-3f);
            fill(1f, 0.125);
            // Its own draws do not reach the copy it samples.
            assertEquals(glassDraws[0] ? 0.25f : 0.5f, texel(p.sceneDepth(), GL_DEPTH_COMPONENT), 1e-6f);
        });
        render();
        assertEquals(textures[0], textures[1]);
        assertEquals(1, graph.depthCopies());
        assertEquals(1, graph.colorCopies());
        assertEquals(W * H * 12L, graph.gpuBytes());
        nativePasses.assertRan();
        glassDraws[0] = true;
        render();
        assertEquals(2, graph.depthCopies());
        assertEquals(1, graph.colorCopies());
    }

    @Test
    void everyPassStartsFromTheBaselineWhateverTheLastLeft() {
        graph.add("messy", 0, FrameGraph.COLOR, p -> {
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            glViewport(0, 0, 1, 1);
            glEnable(GL_BLEND);
            glBlendFunc(GL_ONE, GL_ONE);
            glBlendEquation(GL_FUNC_REVERSE_SUBTRACT);
            glEnable(GL_CULL_FACE);
            glDisable(GL_DEPTH_TEST);
            glDepthMask(false);
            glDepthFunc(GL_ALWAYS);
            glColorMask(false, true, false, true);
            glActiveTexture(GL_TEXTURE7);
        });
        graph.add("next", 0, 0, p -> assertBaseline());
        render();
        assertBaseline();
    }

    private void assertBaseline() {
        assertEquals(scene.getFboId(), glGetInteger(GL_DRAW_FRAMEBUFFER_BINDING));
        assertEquals(scene.getFboId(), glGetInteger(GL_READ_FRAMEBUFFER_BINDING));
        int[] viewport = new int[4];
        glGetIntegerv(GL_VIEWPORT, viewport);
        assertArrayEquals(new int[] {0, 0, W, H}, viewport);
        assertTrue(glIsEnabled(GL_DEPTH_TEST));
        assertTrue(glGetBoolean(GL_DEPTH_WRITEMASK));
        assertEquals(GL_LESS, glGetInteger(GL_DEPTH_FUNC));
        assertFalse(glIsEnabled(GL_BLEND));
        assertEquals(GL_SRC_ALPHA, glGetInteger(GL_BLEND_SRC_RGB));
        assertEquals(GL_ONE_MINUS_SRC_ALPHA, glGetInteger(GL_BLEND_DST_ALPHA));
        assertEquals(GL_FUNC_ADD, glGetInteger(GL_BLEND_EQUATION_RGB));
        assertFalse(glIsEnabled(GL_CULL_FACE));
        assertEquals(GL_TEXTURE0, glGetInteger(GL_ACTIVE_TEXTURE));
        assertEquals(0, glGetInteger(GL_CURRENT_PROGRAM));
    }

    @Test
    void inactivePassesAreSkippedAndTheListenerHearsTheRest() {
        List<String> heard = new ArrayList<>();
        graph.add("a", 0, 0, p -> heard.add("draw a"));
        graph.add("b", 0, 0, () -> false, p -> heard.add("draw b"));
        graph.setListener(new FrameGraph.Listener() {
            @Override
            public void before(String pass) {
                heard.add("before " + pass);
            }

            @Override
            public void after(String pass) {
                heard.add("after " + pass);
            }
        });
        render();
        assertEquals(List.of("before a", "draw a", "after a"), heard);
    }

    @Test
    void aPassThatThrowsEndsTheFrameButNotTheGraph() {
        RuntimeException thrown = new RuntimeException("boom");
        boolean[] fail = {true};
        int[] drawn = {0};
        graph.add("a", 0, BOTH, p -> {
            if (fail[0]) throw thrown;
        });
        graph.add("b", 0, 0, p -> drawn[0]++);
        assertSame(thrown, assertThrows(RuntimeException.class, this::render));
        assertEquals(0, drawn[0]);
        fail[0] = false;
        render();
        assertEquals(1, drawn[0]);
    }

    @Test
    void aPassCannotTakeWhatItDidNotDeclare() {
        graph.add("a", 0, 0, p -> {
            assertThrows(IllegalArgumentException.class, p::sceneDepth);
            assertThrows(IllegalArgumentException.class, () -> p.wrote(FrameGraph.COLOR));
        });
        render();
    }

    /** The native water pass shades from the graph's copies, and frees its own. */
    @Test
    void theWaterPassTakesTheGraphsCopies() {
        CendaRender.requireGl();
        try (CendaRender.Water water = CendaRender.createWater()) {
            water.scene(5, 6);
            assertArrayEquals(new int[] {5, 6}, water.textures());
            water.scene(0, 0);
            assertArrayEquals(new int[] {0, 0}, water.textures());
            assertThrows(IllegalStateException.class, () -> water.scene(5, 0));
        }
    }
}
