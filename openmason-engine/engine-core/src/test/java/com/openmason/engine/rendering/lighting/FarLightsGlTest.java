package com.openmason.engine.rendering.lighting;

import com.openmason.engine.rendering.CendaRender;
import org.junit.jupiter.api.Test;
import org.lwjgl.opengl.GL;

import java.util.Random;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertNotEquals;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;
import static org.lwjgl.glfw.GLFW.*;
import static org.lwjgl.opengl.GL33.*;

/**
 * Real GL, offscreen (opt in with {@code -Dopenmason.lighting.gl=true}): a ground plane lit by every far light the
 * block holds looks the same through the lookup grid of far_lights.glsl as when each pixel tries every light. Prints
 * both GPU times.
 */
class FarLightsGlTest {

    private static final int WIDTH = 1920, HEIGHT = 1080, FRAMES = 20;

    private static final String VERTEX = """
        #version 330 core
        void main() {
            gl_Position = vec4(gl_VertexID == 1 ? 3.0 : -1.0, gl_VertexID == 2 ? 3.0 : -1.0, 0.0, 1.0);
        }
        """;
    /** 480 x 270 blocks of ground, seen from above. */
    private static final String GROUND = """
        out vec4 fragColor;
        void main() {
            vec3 at = vec3((gl_FragCoord.x - 960.0) * 0.25, 0.0, (gl_FragCoord.y - 540.0) * 0.25);
            fragColor = vec4(LIT(at, vec3(0.0, 1.0, 0.0), 1.0), 1.0);
        }
        """;
    private static final String EVERY_LIGHT = """
        vec3 everyFarLight(vec3 worldPos, vec3 normal, float weight) {
            vec3 sum = vec3(0.0);
            for (int i = 0; i < u_farLightCount; i++) {
                vec4 light = u_farLightPos[i];
                vec3 toLight = light.xyz - worldPos;
                float distSq = dot(toLight, toLight);
                if (distSq >= light.w * light.w) continue;
                float dist = sqrt(distSq);
                float diffuse = max(dot(normal, toLight / max(dist, 1e-4)), 0.0);
                sum += u_farLightColor[i].rgb * (pointLightFalloff(dist, light.w) * diffuse);
            }
            return sum * weight;
        }
        """;

    @Test
    void theGridLightsAsEveryLightTriedInTurn() {
        assumeTrue(Boolean.getBoolean("openmason.lighting.gl"), "opt in with -Dopenmason.lighting.gl=true");
        assumeTrue(MasonLights.isAvailable(), "native lights unavailable");
        assertTrue(glfwInit());
        glfwDefaultWindowHints();
        glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
        glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
        long window = glfwCreateWindow(16, 16, "far lights test", 0, 0);
        assertNotEquals(0, window);
        try {
            glfwMakeContextCurrent(window);
            GL.createCapabilities();
            CendaRender.requireGl();
            glBindVertexArray(glGenVertexArrays());
            int color = glGenTextures();
            glBindTexture(GL_TEXTURE_2D, color);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA32F, WIDTH, HEIGHT, 0, GL_RGBA, GL_FLOAT, 0L);
            glBindFramebuffer(GL_FRAMEBUFFER, glGenFramebuffers());
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, color, 0);
            assertEquals(GL_FRAMEBUFFER_COMPLETE, glCheckFramebufferStatus(GL_FRAMEBUFFER));
            glViewport(0, 0, WIDTH, HEIGHT);

            String lights = "#version 330 core\n" + PointLightGlsl.SOURCE + PointLightGlsl.FAR_SOURCE;
            int grid = program(lights + GROUND.replace("LIT", "farLightContribution"));
            int every = program(lights + EVERY_LIGHT + GROUND.replace("LIT", "everyFarLight"));
            try (MasonLights.Block block = MasonLights.Block.create(1)) {
                block.attach(grid, 6, 8);
                block.attach(every, 6, 8);
                for (int count : new int[]{64, MasonLights.MAX_FAR}) {
                    Random random = new Random(count);
                    block.clearLights();
                    for (int i = 0; i < count; i++) {
                        block.addLight(random.nextDouble() * 480 - 240, random.nextDouble() * 6 + 0.5,
                            random.nextDouble() * 270 - 135, 1f, 0.72f, 0.38f, 1f, 1f, 1f, 0f, true);
                    }
                    block.publish(0, 0, 0, 9.5f, 1f, 0.2f, 0.8f);
                    float[] expected = new float[WIDTH * HEIGHT * 4], actual = new float[WIDTH * HEIGHT * 4];
                    double everyMs = draw(every, expected), gridMs = draw(grid, actual);
                    System.out.printf("%d far lights, 1080p: every light %.3f ms, grid %.3f ms%n", count, everyMs, gridMs);
                    int lit = 0;
                    float worst = 0f;
                    for (int i = 0; i < expected.length; i++) {
                        if (i % 4 == 0 && expected[i] > 0f) lit++;
                        worst = Math.max(worst, Math.abs(expected[i] - actual[i]));
                    }
                    assertTrue(lit > 10_000, "the lights reach the ground: " + lit);
                    assertTrue(worst < 1e-4f, count + " lights: worst difference " + worst);
                }
            }
            assertEquals(GL_NO_ERROR, glGetError());
        } finally {
            GL.setCapabilities(null);
            glfwDestroyWindow(window);
            glfwTerminate();
        }
    }

    /** Draws the ground {@link #FRAMES} times into {@code out}; the mean GPU milliseconds of one. */
    private static double draw(int program, float[] out) {
        glUseProgram(program);
        glDrawArrays(GL_TRIANGLES, 0, 3); // a driver may finish compiling at the first draw
        glFinish();
        int query = glGenQueries();
        glBeginQuery(GL_TIME_ELAPSED, query);
        for (int i = 0; i < FRAMES; i++) glDrawArrays(GL_TRIANGLES, 0, 3);
        glEndQuery(GL_TIME_ELAPSED);
        long ns = glGetQueryObjecti64(query, GL_QUERY_RESULT);
        glDeleteQueries(query);
        glReadPixels(0, 0, WIDTH, HEIGHT, GL_RGBA, GL_FLOAT, out);
        return ns / 1e6 / FRAMES;
    }

    private static int program(String fragment) {
        int p = glCreateProgram();
        glAttachShader(p, shader(GL_VERTEX_SHADER, VERTEX));
        glAttachShader(p, shader(GL_FRAGMENT_SHADER, fragment));
        glLinkProgram(p);
        assertEquals(GL_TRUE, glGetProgrami(p, GL_LINK_STATUS), () -> glGetProgramInfoLog(p));
        return p;
    }

    private static int shader(int type, String source) {
        int s = glCreateShader(type);
        glShaderSource(s, source);
        glCompileShader(s);
        assertEquals(GL_TRUE, glGetShaderi(s, GL_COMPILE_STATUS), () -> glGetShaderInfoLog(s));
        return s;
    }
}
