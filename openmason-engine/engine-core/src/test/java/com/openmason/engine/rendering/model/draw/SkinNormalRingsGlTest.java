package com.openmason.engine.rendering.model.draw;

import com.openmason.engine.diagnostics.GpuMemoryTracker;
import com.openmason.engine.rendering.shaders.ShaderProgram;
import com.openmason.engine.rig.CendaRig;
import com.openmason.engine.rig.JointPalette;
import com.openmason.engine.rig.PackedSkin;
import com.openmason.engine.rig.SkinNormalRings;
import org.joml.Matrix3f;
import org.joml.Matrix4f;
import org.joml.Vector3f;
import org.junit.jupiter.api.Test;
import org.lwjgl.BufferUtils;
import org.lwjgl.opengl.GL;

import java.nio.FloatBuffer;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertNotEquals;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;
import static org.lwjgl.glfw.GLFW.*;
import static org.lwjgl.opengl.GL33.*;

/**
 * Real GL (OpenMason #180): the shared normal GLSL lights a skinned vertex with the normal of the skinned SURFACE
 * where its ring is skinned differently. A strip whose weights change from joint 0 through a 50/50 column to joint 1,
 * joint 1 turned 100 deg about Y through the middle: each vertex's {@code modelWorldNormal} is drawn to its own pixel
 * of a float target and compared with the CPU's ring normal over the same quantized weights (and, off the ring, the
 * blended matrix's inverse transpose). The old blended-matrix normal disagrees there, so the check has teeth. Opt in
 * with {@code -Dopenmason.model.gl=true}.
 */
class SkinNormalRingsGlTest {

    private static final int COLUMNS = 5, ROWS = 2, N = COLUMNS * ROWS;

    private static final String VERTEX = "#version 330 core\n" + ModelSkinGlsl.VERTEX + ModelNormalGlsl.VERTEX + """
            layout (location = 0) in vec3 aPos;
            void main() {
                mat4 skin = skinMatrix();
                vNormal = normalize(modelWorldNormal(mat4(1.0), skin));
                vSmooth = modelNormalSmooth();
                gl_Position = vec4((float(gl_VertexID) + 0.5) / float(%d) * 2.0 - 1.0, 0.0, 0.0, 1.0);
                gl_PointSize = 1.0;
            }
            """.formatted(N);
    private static final String FRAGMENT = """
            #version 330 core
            in vec3 vNormal;
            in float vSmooth;
            out vec4 color;
            void main() { color = vec4(vNormal, vSmooth); }
            """;

    private static float[] positions() {
        float[] p = new float[N * 3];
        for (int r = 0; r < ROWS; r++) {
            for (int c = 0; c < COLUMNS; c++) {
                int v = r * COLUMNS + c;
                p[v * 3] = c;
                p[v * 3 + 1] = r;
            }
        }
        return p;
    }

    private static int[] indices() {
        int[] idx = new int[(COLUMNS - 1) * 6];
        int i = 0;
        for (int c = 0; c < COLUMNS - 1; c++) {
            int a = c, b = c + 1, d = COLUMNS + c + 1, e = COLUMNS + c;
            idx[i++] = a; idx[i++] = b; idx[i++] = d;
            idx[i++] = a; idx[i++] = d; idx[i++] = e;
        }
        return idx;
    }

    /** Columns 0-1 on joint 0, column 2 half / half, columns 3-4 on joint 1 (quantized as cr_skin_pack does). */
    private static PackedSkin skin() {
        int[] ranges = new int[N * 2];
        java.util.List<Short> inf = new java.util.ArrayList<>();
        for (int v = 0; v < N; v++) {
            int c = v % COLUMNS;
            ranges[v * 2] = inf.size() / 2;
            if (c == 2) {
                ranges[v * 2 + 1] = 2;
                inf.add((short) 0); inf.add((short) 32768);
                inf.add((short) 1); inf.add((short) 32767);
            } else {
                ranges[v * 2 + 1] = 1;
                inf.add((short) (c < 2 ? 0 : 1)); inf.add((short) 65535);
            }
        }
        short[] s = new short[inf.size()];
        for (int i = 0; i < s.length; i++) s[i] = inf.get(i);
        return new PackedSkin(ranges, s);
    }

    private static Matrix4f joint1() {
        return new Matrix4f().translate(2, 0, 0).rotateY((float) Math.toRadians(100)).translate(-2, 0, 0);
    }

    @Test
    void skinnedNormalsFollowTheSkinnedSurface() {
        assumeTrue(Boolean.getBoolean("openmason.model.gl"), "opt in with -Dopenmason.model.gl=true");
        assumeTrue(CendaRig.isAvailable(), "native rig unavailable");
        assertTrue(glfwInit(), "GLFW display unavailable");
        glfwDefaultWindowHints();
        glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
        glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
        glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);
        long window = glfwCreateWindow(16, 16, "ring normals", 0, 0);
        assertNotEquals(0, window);
        ModelGpuMesh mesh = null;
        JointPaletteTexture palette = null;
        ShaderProgram program = null;
        int fbo = 0, color = 0;
        try {
            glfwMakeContextCurrent(window);
            GL.createCapabilities();
            color = glGenTextures();
            glBindTexture(GL_TEXTURE_2D, color);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA32F, N, 1, 0, GL_RGBA, GL_FLOAT, (FloatBuffer) null);
            glBindTexture(GL_TEXTURE_2D, 0);
            fbo = glGenFramebuffers();
            glBindFramebuffer(GL_FRAMEBUFFER, fbo);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, color, 0);
            assertEquals(GL_FRAMEBUFFER_COMPLETE, glCheckFramebufferStatus(GL_FRAMEBUFFER));
            glViewport(0, 0, N, 1);

            float[] p = positions();
            int[] idx = indices();
            PackedSkin skin = skin();
            mesh = new ModelGpuMesh(false, GpuMemoryTracker.Category.ENTITY_MESH);
            mesh.upload(p, new float[N * 2], idx);
            mesh.updateSkin(skin);
            mesh.updateNormals(new short[N * 2]);  // oct (0, 0) = +Z on every corner
            assertTrue(mesh.hasNormalRings(), "the weight change gives rings");

            JointPalette joints = new JointPalette();
            joints.ensureCapacity(2);
            joints.set(0, new Matrix4f(), new Matrix4f());
            joints.set(1, joint1(), joint1());
            palette = new JointPaletteTexture();
            palette.upload(joints);

            program = new ShaderProgram();
            program.createVertexShader(VERTEX);
            program.createFragmentShader(FRAGMENT);
            program.link();
            program.bind();
            program.setInt("u_jointPalette", JointPaletteTexture.DEFAULT_UNIT);
            program.setInt("u_skinInfluences", ModelSkinGlsl.INFLUENCES_UNIT);
            ModelMorphGlsl.bindSamplerUnits(program);
            ModelNormalGlsl.bindSamplerUnits(program);
            program.setBool("u_skinned", true);
            program.setBool("u_hasNormals", true);

            float[] withRings = draw(program, mesh, palette, true);
            float[] matrixOnly = draw(program, mesh, palette, false);
            assertEquals(GL_NO_ERROR, glGetError());

            SkinNormalRings rings = SkinNormalRings.build(p, idx, skin);
            float[] posed = pose(p, skin);
            double worstRing = 0, worstOld = 0;
            for (int v = 0; v < N; v++) {
                Vector3f expected = expected(v, p, posed, skin, rings);
                Vector3f gpu = new Vector3f(withRings[v * 4], withRings[v * 4 + 1], withRings[v * 4 + 2]);
                double err = Math.toDegrees(gpu.angle(expected));
                assertTrue(err < 0.5, "vertex " + v + ": GPU " + gpu + " vs surface " + expected + " (" + err + " deg)");
                worstRing = Math.max(worstRing, err);
                Vector3f old = new Vector3f(matrixOnly[v * 4], matrixOnly[v * 4 + 1], matrixOnly[v * 4 + 2]);
                worstOld = Math.max(worstOld, Math.toDegrees(old.angle(expected)));
            }
            assertTrue(worstOld > 10, "the blended-matrix normal is off the surface somewhere (" + worstOld + " deg)");
        } finally {
            if (program != null) program.cleanup();
            if (palette != null) palette.close();
            if (mesh != null) mesh.close();
            if (fbo != 0) glDeleteFramebuffers(fbo);
            if (color != 0) glDeleteTextures(color);
            GL.setCapabilities(null);
            glfwDestroyWindow(window);
            glfwTerminate();
        }
    }

    private static float[] draw(ShaderProgram program, ModelGpuMesh mesh, JointPaletteTexture palette, boolean rings) {
        glClearColor(0, 0, 0, 0);
        glClear(GL_COLOR_BUFFER_BIT);
        palette.bind(JointPaletteTexture.DEFAULT_UNIT);
        mesh.bindSkinInfluences(ModelSkinGlsl.INFLUENCES_UNIT);
        if (rings) ModelNormalGlsl.beginRings(program, mesh); else program.setBool("u_ringNormals", false);
        glBindVertexArray(mesh.vao());
        glDrawArrays(GL_POINTS, 0, N);
        glBindVertexArray(0);
        ModelNormalGlsl.endRings(program);
        FloatBuffer px = BufferUtils.createFloatBuffer(N * 4);
        glReadPixels(0, 0, N, 1, GL_RGBA, GL_FLOAT, px);
        float[] out = new float[N * 4];
        px.get(out);
        return out;
    }

    private static Matrix4f blended(PackedSkin skin, int v) {
        Matrix4f m = new Matrix4f().zero();
        int off = skin.ranges()[v * 2], count = skin.ranges()[v * 2 + 1];
        for (int k = 0; k < count; k++) {
            int joint = Short.toUnsignedInt(skin.influences()[(off + k) * 2]);
            float w = Short.toUnsignedInt(skin.influences()[(off + k) * 2 + 1]) / 65535f;
            Matrix4f j = joint == 0 ? new Matrix4f() : joint1();
            for (int c = 0; c < 4; c++) {
                for (int r = 0; r < 4; r++) m.setRowColumn(r, c, m.getRowColumn(r, c) + w * j.getRowColumn(r, c));
            }
        }
        return m;
    }

    private static float[] pose(float[] p, PackedSkin skin) {
        float[] out = new float[p.length];
        for (int v = 0; v < N; v++) {
            Vector3f q = blended(skin, v).transformPosition(new Vector3f(p[v * 3], p[v * 3 + 1], p[v * 3 + 2]));
            out[v * 3] = q.x;
            out[v * 3 + 1] = q.y;
            out[v * 3 + 2] = q.z;
        }
        return out;
    }

    /** The shader's normal, on the CPU: the ring's rest-to-posed turn of +Z, else the inverse transpose. */
    private static Vector3f expected(int v, float[] p, float[] posed, PackedSkin skin, SkinNormalRings rings) {
        Vector3f n = new Vector3f(0, 0, 1);
        int off = rings.ranges()[v * 2], packed = rings.ranges()[v * 2 + 1];
        int nb = packed & 0xff, nt = packed >>> 8;
        if (nt == 0) {
            Matrix3f s = new Matrix3f();
            blended(skin, v).get3x3(s);
            return s.invert().transpose().transform(n).normalize();
        }
        Vector3f n0 = new Vector3f(), n1 = new Vector3f();
        for (int t = 0; t < nt; t++) {
            int pair = rings.data()[off + nb + t];
            int a = rings.data()[off + (pair & 0xffff)], b = rings.data()[off + (pair >>> 16)];
            n0.add(edge(p, a, v).cross(edge(p, b, v)));
            n1.add(edge(posed, a, v).cross(edge(posed, b, v)));
        }
        n0.normalize();
        n1.normalize();
        Vector3f c = new Vector3f(n0).cross(n1);
        float d = n0.dot(n1);
        Vector3f cv = new Vector3f(c).cross(n);
        Vector3f ccv = new Vector3f(c).cross(cv).div(1 + d);
        return new Vector3f(n).add(cv).add(ccv).normalize();
    }

    private static Vector3f edge(float[] p, int a, int self) {
        return new Vector3f(p[a * 3] - p[self * 3], p[a * 3 + 1] - p[self * 3 + 1], p[a * 3 + 2] - p[self * 3 + 2]);
    }
}
