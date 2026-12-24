package com.openmason.engine.rendering.lighting;

import com.openmason.engine.rendering.CendaRender;
import com.openmason.engine.rendering.gl.NativePassCheck;
import org.junit.jupiter.api.Test;
import org.lwjgl.opengl.GL;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertNotEquals;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;
import static org.lwjgl.glfw.GLFW.*;
import static org.lwjgl.opengl.GL31.*;

/**
 * Real GL, offscreen (opt in with {@code -Dopenmason.lighting.gl=true}): the light block and the bounce atlas change the
 * binding point and the unit they are given, and nothing else a host has bound.
 */
class LightBindingsGlTest {

    private static final int BINDING = 1;
    private static final int UNIT = 8;

    @Test
    void theBlockAndTheAtlasBindOnlyWhereTheyAreTold() {
        assumeTrue(Boolean.getBoolean("openmason.lighting.gl"), "opt in with -Dopenmason.lighting.gl=true");
        assumeTrue(MasonLights.isAvailable(), "native lights unavailable");
        assertTrue(glfwInit());
        glfwDefaultWindowHints();
        glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
        glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
        long window = glfwCreateWindow(16, 16, "light bindings test", 0, 0);
        assertNotEquals(0, window);
        MasonLights.Block block = null;
        MasonLights.Indirect indirect = null;
        try {
            glfwMakeContextCurrent(window);
            GL.createCapabilities();
            CendaRender.requireGl();
            int uniforms = glGenBuffers(), volume = glGenTextures();
            glBindBuffer(GL_UNIFORM_BUFFER, uniforms);
            glActiveTexture(GL_TEXTURE0 + 3);
            glBindTexture(GL_TEXTURE_3D, volume);
            glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
            NativePassCheck nativePasses = NativePassCheck.start();

            block = MasonLights.Block.create(BINDING);
            block.addLight(1, 2, 3, 1f, 0.8f, 0.5f, 1f, 1f, 1f, 0f, false);
            block.publish(0, 0, 0, 9f, 1f, 0.2f, 0.8f);
            block.setFlags(true, true);
            assertEquals(block.buffer(), glGetIntegeri(GL_UNIFORM_BUFFER_BINDING, BINDING));
            block.bind(true);
            assertNotEquals(block.buffer(), glGetIntegeri(GL_UNIFORM_BUFFER_BINDING, BINDING));
            block.bind(false);

            indirect = MasonLights.Indirect.create(1);
            assertTrue(indirect.check(0, 0.5f, 0.5f, 0.5f, 1));
            byte[] cells = new byte[MasonLights.INDIRECT_CELLS];
            cells[0] = 1;
            assertTrue(indirect.submit(0, cells, 9f));
            indirect.bind(UNIT);

            assertEquals(volume, glGetInteger(GL_TEXTURE_BINDING_3D));
            assertEquals(uniforms, glGetInteger(GL_UNIFORM_BUFFER_BINDING));
            glActiveTexture(GL_TEXTURE0 + UNIT);
            assertNotEquals(0, glGetInteger(GL_TEXTURE_BINDING_3D));
            assertEquals(GL_NO_ERROR, glGetError());
            nativePasses.stop().assertClean();
        } finally {
            if (indirect != null) indirect.close();
            if (block != null) block.close();
            GL.setCapabilities(null);
            glfwDestroyWindow(window);
            glfwTerminate();
        }
    }
}
