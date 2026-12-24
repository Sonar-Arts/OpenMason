package com.openmason.engine.rendering.lighting;

import com.openmason.engine.rendering.CendaRender;
import com.openmason.engine.rendering.gl.NativePassCheck;
import org.junit.jupiter.api.Test;
import org.lwjgl.opengl.GL;
import org.lwjgl.opengl.GL32;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertNotEquals;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;
import static org.lwjgl.glfw.GLFW.*;
import static org.lwjgl.opengl.GL30.*;

/**
 * Real GL, offscreen (opt in with {@code -Dopenmason.lighting.gl=true}): a point-shadow face without moving casters is
 * copied from the cached terrain once, then left alone - and never shows a caster that has gone.
 */
class PointShadowStillFaceGlTest {

    private static final int UNIT = 6;

    @Test
    void aFaceWithoutCastersIsCopiedOnlyWhenItShowsSomethingElse() {
        assumeTrue(Boolean.getBoolean("openmason.lighting.gl"), "opt in with -Dopenmason.lighting.gl=true");
        assumeTrue(MasonLights.isAvailable(), "native lights unavailable");
        glfwInitHint(GLFW_PLATFORM, GLFW_PLATFORM_NULL);
        assertTrue(glfwInit());
        glfwDefaultWindowHints();
        glfwWindowHint(GLFW_CONTEXT_CREATION_API, GLFW_EGL_CONTEXT_API);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
        glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
        long window = glfwCreateWindow(16, 16, "point shadow test", 0, 0);
        assertNotEquals(0, window);
        MasonLights.PointShadows shadows = null;
        try {
            glfwMakeContextCurrent(window);
            GL.createCapabilities();
            CendaRender.requireGl();
            NativePassCheck nativePasses = NativePassCheck.start();
            MasonLights.PointShadowSettings d = MasonLights.PointShadowSettings.defaults();
            shadows = MasonLights.PointShadows.create(new MasonLights.PointShadowSettings(2, 16, d.radius(),
                    d.nearPlane(), d.cubeEdge(), 1f, 1f));

            int own = glGenTextures(), target = glGenFramebuffers(); // bound while the pass makes its arrays
            glBindTexture(GL_TEXTURE_2D_ARRAY, own);
            glBindFramebuffer(GL_FRAMEBUFFER, target);
            frame(shadows, 0.25f, 0f);                          // terrain drawn, no caster
            assertEquals(own, glGetInteger(GL_TEXTURE_BINDING_2D_ARRAY));
            assertEquals(target, glGetInteger(GL_FRAMEBUFFER_BINDING));
            assertEquals(6, shadows.copies());
            assertEquals(0.25f, depth(), 1e-4f);
            frame(shadows, 0.9f, 0f);                           // nothing changed: nothing copied
            assertEquals(6, shadows.copies());
            assertEquals(0.25f, depth(), 1e-4f);
            frame(shadows, 0.9f, 0.1f);                         // a caster steps in
            assertEquals(12, shadows.copies());
            assertEquals(0.1f, depth(), 1e-4f);
            frame(shadows, 0.9f, 0f);                           // and out: its shadow must go
            assertEquals(18, shadows.copies());
            assertEquals(0.25f, depth(), 1e-4f);
            glDeleteTextures(own);
            glDeleteFramebuffers(target);
            shadows.invalidate();                               // new terrain under a still face
            frame(shadows, 0.6f, 0f);
            assertEquals(24, shadows.copies());
            assertEquals(0.6f, depth(), 1e-4f);
            assertEquals(GL_NO_ERROR, glGetError());
            nativePasses.stop().assertClean();
        } finally {
            if (shadows != null) shadows.close();
            GL.setCapabilities(null);
            glfwDestroyWindow(window);
            glfwTerminate();
            glfwInitHint(GLFW_PLATFORM, GLFW_ANY_PLATFORM);
        }
    }

    /** One frame of one light: {@code terrain} is drawn when the plan asks, {@code caster} (0 = none) every frame. */
    private static void frame(MasonLights.PointShadows shadows, float terrain, float caster) {
        shadows.clearCubes();
        shadows.clearCasters();
        shadows.plan(0, 0, 0, new float[] {1, 2, 3}, 1);
        shadows.begin();
        for (int face = 0; face < MasonLights.SHADOW_FACES; face++) {
            if (shadows.view(0, face).refresh()) {
                shadows.terrain(0, face);
                fill(terrain);
            }
            if (caster > 0f) {
                shadows.casters(0, face);
                fill(caster);
            } else {
                shadows.noCasters(0, face);
            }
        }
        shadows.end(UNIT);
    }

    private static void fill(float depth) {
        glClearDepth(depth);
        glClear(GL_DEPTH_BUFFER_BIT);
        glClearDepth(1);
    }

    /** The live array's depth in face 4 of the light. */
    private static float depth() {
        glActiveTexture(GL_TEXTURE0 + UNIT);
        int live = glGetInteger(GL_TEXTURE_BINDING_2D_ARRAY);
        int fbo = glGenFramebuffers();
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        GL32.glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, live, 0, 4);
        glReadBuffer(GL_NONE);
        float[] out = new float[1];
        glReadPixels(8, 8, 1, 1, GL_DEPTH_COMPONENT, GL_FLOAT, out);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glDeleteFramebuffers(fbo);
        return out[0];
    }
}
