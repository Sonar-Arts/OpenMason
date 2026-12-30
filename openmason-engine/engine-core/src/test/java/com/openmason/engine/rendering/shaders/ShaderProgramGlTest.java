package com.openmason.engine.rendering.shaders;

import org.joml.Matrix4f;
import org.joml.Vector2f;
import org.joml.Vector3f;
import org.joml.Vector4f;
import org.junit.jupiter.api.AfterEach;
import org.junit.jupiter.api.BeforeEach;
import org.junit.jupiter.api.Test;
import org.lwjgl.opengl.GL;

import java.io.ByteArrayInputStream;
import java.nio.charset.StandardCharsets;
import java.util.Map;

import static org.junit.jupiter.api.Assertions.assertArrayEquals;
import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertNotEquals;
import static org.junit.jupiter.api.Assertions.assertThrows;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;
import static org.lwjgl.glfw.GLFW.*;
import static org.lwjgl.opengl.GL33.*;

/**
 * {@link ShaderProgram} on a real context: every kind of uniform arrives, strict setters throw for a name nobody created
 * and tolerant ones ignore it, a compile error names the file and line. Opt in with {@code -Dopenmason.shaders.gl=true}.
 */
class ShaderProgramGlTest {

    private static final String VERT = "#version 330 core\nuniform mat4 m;\nvoid main() { gl_Position = m * vec4(1.0); }\n";
    private static final String FRAG = """
        #version 330 core
        uniform float f; uniform int i; uniform bool b; uniform vec2 v2; uniform vec3 v3; uniform vec4 v4;
        out vec4 color;
        void main() { color = v4 + vec4(v3, f) + vec4(v2, float(i), b ? 1.0 : 0.0); }
        """;

    private long window;

    @BeforeEach
    void createContext() {
        assumeTrue(Boolean.getBoolean("openmason.shaders.gl"), "opt in with -Dopenmason.shaders.gl=true");
        assertTrue(glfwInit(), "GLFW display unavailable");
        glfwDefaultWindowHints();
        glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
        glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
        glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);
        window = glfwCreateWindow(16, 16, "Shader program test", 0, 0);
        assertNotEquals(0, window);
        glfwMakeContextCurrent(window);
        GL.createCapabilities();
    }

    @AfterEach
    void destroyContext() {
        if (window != 0) glfwDestroyWindow(window);
    }

    private static ShaderProgram program(String vert, String frag) {
        ShaderProgram p = new ShaderProgram();
        p.createVertexShader(vert);
        p.createFragmentShader(frag);
        p.link();
        return p;
    }

    private static float[] uniform(ShaderProgram p, String name, int size) {
        float[] out = new float[size];
        glGetUniformfv(p.getProgramId(), glGetUniformLocation(p.getProgramId(), name), out);
        return out;
    }

    @Test
    void bothWaysToSetAUniform() {
        ShaderProgram p = program(VERT, FRAG);
        p.bind();
        assertEquals(p.getProgramId(), glGetInteger(GL_CURRENT_PROGRAM));
        Matrix4f m = new Matrix4f().perspective(1f, 1.5f, 0.1f, 10f).translate(1f, 2f, 3f);
        p.setMat4("m", m);
        p.setFloat("f", 0.25f);
        p.setInt("i", -3);
        p.setBool("b", true);
        p.setVec2("v2", new Vector2f(1f, 2f));
        p.setVec3("v3", new Vector3f(3f, 4f, 5f));
        p.setVec4("v4", new Vector4f(6f, 7f, 8f, 9f));
        assertArrayEquals(m.get(new float[16]), uniform(p, "m", 16));
        assertArrayEquals(new float[] {0.25f}, uniform(p, "f", 1));
        assertArrayEquals(new float[] {-3f}, uniform(p, "i", 1));
        assertArrayEquals(new float[] {1f}, uniform(p, "b", 1));
        assertArrayEquals(new float[] {1f, 2f}, uniform(p, "v2", 2));
        assertArrayEquals(new float[] {3f, 4f, 5f}, uniform(p, "v3", 3));
        assertArrayEquals(new float[] {6f, 7f, 8f, 9f}, uniform(p, "v4", 4));

        ShaderProgram strict = ShaderProgram.adopt(p.getProgramId());
        assertThrows(RuntimeException.class, () -> strict.setUniform("f", 1f), "never created");
        strict.createUniform("f");
        strict.setUniform("f", 2f);
        assertArrayEquals(new float[] {2f}, uniform(p, "f", 1));
        strict.createUniform("nowhere");
        assertThrows(RuntimeException.class, () -> strict.setUniform("nowhere", 1f), "the program has none");
        assertEquals(-1, strict.getUniformLocation("nowhere"));
        strict.setFloat("nowhere", 1f);
        assertEquals(GL_NO_ERROR, glGetError());

        strict.cleanup();
        assertTrue(glIsProgram(p.getProgramId()), "adopted: its owner deletes it");
        p.cleanup();
        assertEquals(0, glGetInteger(GL_CURRENT_PROGRAM));
        assertEquals(GL_NO_ERROR, glGetError());
    }

    @Test
    void aCompileErrorNamesItsFileAndLine() {
        Map<String, String> files = Map.of("/test/main.frag", "#version 330 core\n#include \"/test/part.glsl\"\nvoid main() {}\n",
            "/test/part.glsl", "float fine() { return 1.0; }\nfloat broken() { return missing; }\n");
        String text = ShaderResourceLoader.load("/test/main.frag",
            path -> files.containsKey(path) ? new ByteArrayInputStream(files.get(path).getBytes(StandardCharsets.UTF_8)) : null);
        ShaderProgram p = new ShaderProgram();
        String error = assertThrows(RuntimeException.class, () -> p.createFragmentShader(text)).getMessage();
        assertTrue(error.contains("/test/part.glsl:2: "), error);
        assertThrows(RuntimeException.class, () -> p.createVertexShader(" "), "an empty source");
        p.cleanup();
        assertEquals(GL_NO_ERROR, glGetError());
    }
}
