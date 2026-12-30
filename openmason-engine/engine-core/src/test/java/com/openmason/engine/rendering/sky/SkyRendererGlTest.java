package com.openmason.engine.rendering.sky;

import com.openmason.engine.atmosphere.CelestialState;
import com.openmason.engine.atmosphere.SkyState;
import com.openmason.engine.rendering.gl.NativePassCheck;
import org.joml.Matrix4f;
import org.joml.Vector3f;
import org.junit.jupiter.api.Test;
import org.lwjgl.opengl.GL;

import java.nio.ByteBuffer;
import java.util.Arrays;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertNotEquals;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;
import static org.lwjgl.glfw.GLFW.*;
import static org.lwjgl.opengl.GL33.*;

/**
 * The binding on a real context: a painted sky, sent field by field, comes out blue and leaves the state alone. What each
 * field does is ctest {@code sky}'s. Opt in with {@code -Dopenmason.sky.gl=true}.
 */
class SkyRendererGlTest {

    @Test
    void aBlueSkyIsDrawn() {
        assumeTrue(Boolean.getBoolean("openmason.sky.gl"), "opt in with -Dopenmason.sky.gl=true");
        assertTrue(glfwInit(), "GLFW display unavailable");
        glfwDefaultWindowHints();
        glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
        glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
        glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);
        long window = glfwCreateWindow(32, 32, "Sky test", 0, 0);
        assertNotEquals(0, window);
        glfwMakeContextCurrent(window);
        GL.createCapabilities();
        com.openmason.engine.rendering.CendaRender.requireGl();
        NativePassCheck passes = NativePassCheck.start();

        int color = glGenTextures(), fbo = glGenFramebuffers();
        glBindTexture(GL_TEXTURE_2D, color);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA32F, 32, 32, 0, GL_RGBA, GL_FLOAT, (ByteBuffer) null);
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, color, 0);
        glViewport(0, 0, 32, 32);
        glEnable(GL_BLEND);
        glEnable(GL_CULL_FACE);

        SkyRenderer renderer = new SkyRenderer();
        renderer.renderSky(new Matrix4f().perspective(1f, 1f, 0.1f, 1500f), new Matrix4f().rotateX(-0.6f),
            new Vector3f(5f, 70f, 5f), SkyParams.of(paintedBlue(), noon(), 0f, 0.1f, 0f));
        float[] pixel = new float[4];
        glReadPixels(16, 16, 1, 1, GL_RGBA, GL_FLOAT, pixel);
        assertTrue(pixel[2] > 0.05f && pixel[2] > pixel[0] * 1.5f, "blue: " + Arrays.toString(pixel));
        assertTrue(glIsEnabled(GL_BLEND) && glIsEnabled(GL_CULL_FACE), "the host's state");
        assertEquals(color, glGetInteger(GL_TEXTURE_BINDING_2D), "its texture");
        renderer.cleanup();
        renderer.cleanup();
        assertEquals(GL_NO_ERROR, glGetError());
        passes.stop();
        glfwDestroyWindow(window);
        passes.assertClean();
    }

    private static CelestialState noon() {
        return new CelestialState(0, 6000, 0.25f, 0f, 0f, 1f, 0f, 0f, -1f, 0f, 0f, 0.7f, -0.7f, 90f, 0.5f, 3.14f, 1f, 1f);
    }

    private static SkyState paintedBlue() {
        Vector3f blue = new Vector3f(0.2f, 0.4f, 0.9f), none = new Vector3f(), up = new Vector3f(0f, 1f, 0f), white = new Vector3f(1f);
        return new SkyState(1f, 1f, 0f, 1f, 0f, 0.82f, 0f, 1f, 1f, blue, blue, blue, blue, blue, blue, none, -1f, none, none, 0f, 0f,
            up, white, white, new Vector3f(0f, -1f, 0f), 0.5f, up, white, false, none, 1f, 0f);
    }
}
