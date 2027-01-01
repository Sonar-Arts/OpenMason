package com.openmason.engine.rendering.model.draw;

import java.lang.foreign.ValueLayout;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.Arena;
import com.openmason.engine.abi.RigAbi;
import com.openmason.engine.abi.ModelLoadAbi;
import com.openmason.engine.abi.ModelDrawAbi;
import com.openmason.engine.rig.RigClip;
import com.openmason.engine.testing.ModelInCode;
import com.openmason.engine.testing.GlWindow;
import com.openmason.engine.anim.AnimClipDocument;
import com.openmason.engine.entity.model.EntityGeometry;
import com.openmason.engine.rendering.gl.NativePassCheck;
import com.openmason.engine.rig.CendaRig;
import com.openmason.engine.rig.JointPalette;
import org.joml.Matrix4f;
import org.joml.Vector3f;
import org.joml.Vector4f;
import org.junit.jupiter.api.AfterEach;
import org.junit.jupiter.api.BeforeEach;
import org.junit.jupiter.api.Test;
import org.lwjgl.BufferUtils;
import org.lwjgl.opengl.GL;

import java.nio.ByteBuffer;
import java.nio.FloatBuffer;
import java.util.List;

import static org.junit.jupiter.api.Assertions.assertArrayEquals;
import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertNotEquals;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;
import static org.lwjgl.opengl.GL30.*;

/**
 * Real GL (opt in with {@code -Dopenmason.model.gl=true}): shape keys (#171) and vertex-group masks (#172) on the GPU.
 * <ul>
 *   <li>The engine GLSL ({@link ModelSkinGlsl#VERTEX} with {@link ModelMorphGlsl}) run over a {@link ModelGpuMesh} with
 *       transform feedback: morphed positions == {@code cr_morph_apply}, morphed normals == its normals, and
 *       morphed-then-skinned == {@code cr_skin_deform_morphed}; weights from a sampled OMANIM 1.3 clip reach it.</li>
 *   <li>{@link ModelRenderer} draws the morphed shape (pixels) and, given an appearance hiding a group, issues exactly
 *       the surviving triangles (a primitives-generated query).</li>
 *   <li>A mesh without shape keys draws the same pixels with or without an appearance carrying weights.</li>
 * </ul>
 */
class ModelMorphGlTest {

    private static final int SIZE = 64;
    private static final float EPS = 2e-5f;

    private GlWindow window;
    private NativePassCheck nativePasses;
    private int fbo, colorTex, depthRb;
    private ModelRenderer renderer;
    private final Matrix4f projection = new Matrix4f().perspective((float) Math.toRadians(90), 1f, 0.1f, 100f);

    @BeforeEach
    void createContext() {
        assumeTrue(Boolean.getBoolean("openmason.model.gl"), "opt in with -Dopenmason.model.gl=true");
        assumeTrue(CendaRig.isAvailable(), "native rig unavailable");
        window = GlWindow.open(16, 16);
        nativePasses = NativePassCheck.start();

        colorTex = glGenTextures();
        glBindTexture(GL_TEXTURE_2D, colorTex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, SIZE, SIZE, 0, GL_RGBA, GL_UNSIGNED_BYTE, (ByteBuffer) null);
        glBindTexture(GL_TEXTURE_2D, 0);
        depthRb = glGenRenderbuffers();
        glBindRenderbuffer(GL_RENDERBUFFER, depthRb);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, SIZE, SIZE);
        fbo = glGenFramebuffers();
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, colorTex, 0);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, depthRb);
        assertEquals(GL_FRAMEBUFFER_COMPLETE, glCheckFramebufferStatus(GL_FRAMEBUFFER));
        glViewport(0, 0, SIZE, SIZE);

        renderer = new ModelRenderer();
        renderer.initialize();
        assertTrue(renderer.isInitialized());
    }

    @AfterEach
    void destroyContext() {
        if (window == null) return;
        if (renderer != null) renderer.cleanup();
        glDeleteFramebuffers(fbo);
        glDeleteRenderbuffers(depthRb);
        glDeleteTextures(colorTex);
        int error = glGetError();
        nativePasses.stop();
        GL.setCapabilities(null);
        window.close();
        assertEquals(GL_NO_ERROR, error, "GL error during the test");
        nativePasses.assertClean();
    }

    // --- fixtures ----------------------------------------------------------------------------------------

    /**
     * Two parts of a small square each at z = -2: "mover" centred at x = -0.5, "rider" at x = +0.5 (pixels 24 / 40).
     * Shape key "slide" moves every rider vertex by +1 in x (16 px) and turns its normal. Rider vertices optionally skinned
     * to the mover.
     */
    private static EntityGeometry squares(boolean riderSkinned) {
        ModelInCode squares = twoSquares()
            .shapeKey("slide", 0, 1, new int[]{0, 1, 2, 3}, new float[]{1, 0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0},
                new float[]{0.5f, 0, 0, 0.5f, 0, 0, 0, 0.5f, 0, 0, 0, 0});
        return (riderSkinned ? squares.skinnedTo("mover") : squares).load();
    }

    /** One material (id 0) of a colour alone, so the lit pass draws the squares too. */
    private static ModelInCode twoSquares() {
        return new ModelInCode().color(0, 0.8f, 0.5f, 0.2f).part("mover").square(0, -0.5f, -2, 0.15f)
            .part("rider").square(0, 0.5f, -2, 0.15f);
    }

    // --- transform feedback over the engine GLSL --------------------------------------------------------

    private static final String TF_VERTEX = """
            #version 330 core
            layout (location = 0) in vec3 aPos;
            """ + ModelSkinGlsl.VERTEX + """
            out vec3 vPos;
            out vec3 vNorm;
            void main() {
                mat4 s = skinMatrix();
                vPos = skinPosition(s, morphPosition(aPos)).xyz;
                vNorm = morphNormal(vec3(0.0, 0.0, 1.0));
                gl_Position = vec4(0.0);
            }
            """;

    private record Captured(float[] positions, float[] normals) {}

    /** Runs the engine morph + skin GLSL over every vertex of {@code mesh} with {@code weights} and {@code palette}. */
    private static Captured capture(ModelGpuMesh mesh, float[] weights, JointPalette palette) {
        int vs = glCreateShader(GL_VERTEX_SHADER);
        glShaderSource(vs, TF_VERTEX);
        glCompileShader(vs);
        assertEquals(GL_TRUE, glGetShaderi(vs, GL_COMPILE_STATUS), glGetShaderInfoLog(vs));
        int program = glCreateProgram();
        glAttachShader(program, vs);
        glTransformFeedbackVaryings(program, new CharSequence[]{"vPos", "vNorm"}, GL_INTERLEAVED_ATTRIBS);
        glLinkProgram(program);
        assertEquals(GL_TRUE, glGetProgrami(program, GL_LINK_STATUS), glGetProgramInfoLog(program));
        glUseProgram(program);
        glUniform1i(glGetUniformLocation(program, "u_jointPalette"), JointPaletteTexture.DEFAULT_UNIT);
        glUniform1i(glGetUniformLocation(program, "u_skinInfluences"), ModelSkinGlsl.INFLUENCES_UNIT);
        glUniform1i(glGetUniformLocation(program, "u_morphDeltas"), ModelMorphGlsl.DELTAS_UNIT);
        glUniform1i(glGetUniformLocation(program, "u_morphNormalDeltas"), ModelMorphGlsl.NORMALS_UNIT);
        glUniform1i(glGetUniformLocation(program, "u_morphWeights"), ModelMorphGlsl.WEIGHTS_UNIT);
        glUniform1i(glGetUniformLocation(program, "u_skinned"), palette != null ? 1 : 0);
        glUniform1i(glGetUniformLocation(program, "u_morphed"), 1);
        glUniform1i(glGetUniformLocation(program, "u_morphNormals"),
                (HostPass.has(mesh) & ModelDrawAbi.MMD_MESH_MORPH_NORMALS) != 0 ? 1 : 0);

        JointPaletteTexture paletteTexture = new JointPaletteTexture();
        if (palette != null) {
            paletteTexture.upload(palette);
            paletteTexture.bind(JointPaletteTexture.DEFAULT_UNIT);
        }
        HostPass.bind(mesh, weights);

        int n = mesh.vertexCount();
        int tf = glGenBuffers();
        glBindBuffer(GL_TRANSFORM_FEEDBACK_BUFFER, tf);
        glBufferData(GL_TRANSFORM_FEEDBACK_BUFFER, 24L * n, GL_STATIC_READ);
        glBindBufferBase(GL_TRANSFORM_FEEDBACK_BUFFER, 0, tf);
        glEnable(GL_RASTERIZER_DISCARD);
        glBindVertexArray(mesh.vao());
        glBeginTransformFeedback(GL_POINTS);
        glDrawArrays(GL_POINTS, 0, n);
        glEndTransformFeedback();
        glDisable(GL_RASTERIZER_DISCARD);
        glBindVertexArray(0);
        FloatBuffer out = BufferUtils.createFloatBuffer(6 * n);
        glGetBufferSubData(GL_TRANSFORM_FEEDBACK_BUFFER, 0L, out);
        glBindBufferBase(GL_TRANSFORM_FEEDBACK_BUFFER, 0, 0);
        glDeleteBuffers(tf);
        HostPass.unbind();
        paletteTexture.close();
        glUseProgram(0);
        glDeleteProgram(program);
        glDeleteShader(vs);

        float[] p = new float[n * 3], nn = new float[n * 3];
        for (int v = 0; v < n; v++) {
            for (int c = 0; c < 3; c++) {
                p[v * 3 + c] = out.get(v * 6 + c);
                nn[v * 3 + c] = out.get(v * 6 + 3 + c);
            }
        }
        return new Captured(p, nn);
    }

    private static ModelGpuMesh upload(EntityGeometry g) {
        ModelGpuMesh mesh = new ModelGpuMesh();
        mesh.upload(g);
        return mesh;
    }

    /** The CPU's own ({@code cr_morph_apply}) on the rest positions and normals of +Z. */
    private static Captured onTheCpu(EntityGeometry g, float... weights) {
        int n = g.vertexCount();
        float[] up = new float[n * 3];
        for (int v = 0; v < n; v++) up[v * 3 + 2] = 1f;
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment out = arena.allocate(ValueLayout.JAVA_FLOAT, n * 6L);
            assertEquals(RigAbi.CR_OK, RigAbi.cr_morph_apply(ModelLoadAbi.mml_morphs(g.nativeHandle()),
                    arena.allocateFrom(ValueLayout.JAVA_FLOAT, weights), weights.length,
                    arena.allocateFrom(ValueLayout.JAVA_FLOAT, g.vertices()), arena.allocateFrom(ValueLayout.JAVA_FLOAT, up),
                    out, out.asSlice(n * 12L)));
            float[] all = out.toArray(ValueLayout.JAVA_FLOAT);
            return new Captured(java.util.Arrays.copyOf(all, n * 3), java.util.Arrays.copyOfRange(all, n * 3, n * 6));
        }
    }

    @Test
    void gpuMorphEqualsTheNativeApply() {
        EntityGeometry g = squares(false);
        try (ModelGpuMesh mesh = upload(g)) {
            assertTrue(mesh.hasMorphs());
            for (float weight : new float[]{0f, 1f, 0.37f, 3f, Float.NaN}) {
                Captured gpu = capture(mesh, new float[]{weight}, null), cpu = onTheCpu(g, weight);
                assertArrayEquals(cpu.positions(), gpu.positions(), EPS, "positions at " + weight);
                assertArrayEquals(cpu.normals(), gpu.normals(), EPS, "normals at " + weight);
            }
            // No weights = the keys' defaults.
            assertArrayEquals(g.vertices(), capture(mesh, null, null).positions(), 0f);
            assertArrayEquals(new float[]{1f}, mesh.clampedMorphWeights(new float[]{3f}));
            assertArrayEquals(new float[]{0f}, mesh.clampedMorphWeights(null));
        }
    }

    @Test
    void aVertexMorphsThenFollowsItsJoint() {
        EntityGeometry g = squares(true);
        JointPalette palette = ModelPoseSolver.pose(g,
                ClipLayers.single(ModelInCode.pose("mover", new Vector3f(0, 0.5f, 0), new Vector3f(0, 0, 10)), 0f),
                new Matrix4f().translation(0.1f, 0f, 0f), 0f, 0f, null, new JointPalette());
        Matrix4f mover = palette.skinMatrix(0, new Matrix4f());
        float[] want = onTheCpu(g, 0.75f).positions();
        for (int v = 0; v < want.length; v += 3) {
            Vector3f moved = mover.transformPosition(new Vector3f(want[v], want[v + 1], want[v + 2]));
            for (int c = 0; c < 3; c++) want[v + c] = moved.get(c);
        }
        try (ModelGpuMesh mesh = upload(g)) {
            assertArrayEquals(want, capture(mesh, new float[]{0.75f}, palette).positions(), EPS);
        }
    }

    @Test
    void aClipsWeightsReachTheShader() {
        EntityGeometry g = squares(false);
        AnimClipDocument doc = ModelInCode.clip(1f, false);
        doc.setMorphTrack(new AnimClipDocument.Curve("slide", List.of(
                AnimClipDocument.CurveKey.linear(0f, 0f), AnimClipDocument.CurveKey.linear(1f, 1f))));
        RigClip clip = RigClip.of(doc);
        float[] weights = ModelPoseSolver.morphWeights(g, ClipLayers.single(clip, 0.5f), null);
        assertArrayEquals(new float[]{0.5f}, weights, 1e-6f);
        try (ModelGpuMesh mesh = upload(g)) {
            Captured gpu = capture(mesh, weights, null);
            assertEquals(0.5f + 0.15f + 0.5f, gpu.positions()[5 * 3], EPS, "rider corner slid by half a unit");
        }

        // The real renderer: at the clip's end the rider's square slides +1 (pixel 40 -> 56).
        UploadedModel model = UploadedModel.upload(g);
        try {
            JointPalette rest = ModelPoseSolver.pose(g, ClipLayers.REST, new Matrix4f(), 0f, 0f, null, new JointPalette());
            int[] before = drawRow(model, rest, new ModelAppearance());
            assertTrue(before[40] > 0 && before[56] == 0, "rider at 40 with default weights");
            float[] end = ModelPoseSolver.morphWeights(g, ClipLayers.single(clip, 1f), null);
            int[] after = drawRow(model, rest, new ModelAppearance().setMorphWeights(end));
            assertEquals(0, after[40], "rider left 40");
            assertTrue(after[56] > 0, "rider slid to 56");
            assertTrue(after[24] > 0, "the mover stayed");
        } finally {
            model.close();
        }
    }

    private int[] drawRow(UploadedModel model, JointPalette palette, ModelAppearance appearance) {
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glClearColor(0, 0, 0, 0);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        renderer.drawFlat(model.mesh(), model.plan(), palette, new Matrix4f(), projection, new Vector4f(1, 0, 0, 1),
                appearance);
        ByteBuffer px = BufferUtils.createByteBuffer(SIZE * SIZE * 4);
        glReadPixels(0, 0, SIZE, SIZE, GL_RGBA, GL_UNSIGNED_BYTE, px);
        int[] red = new int[SIZE];
        for (int x = 0; x < SIZE; x++) red[x] = px.get((SIZE / 2 * SIZE + x) * 4) & 0xFF;
        return red;
    }

    private int[] drawAll(UploadedModel model, JointPalette palette, ModelAppearance appearance, boolean lit) {
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glClearColor(0, 0, 0, 0);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        if (lit) {
            renderer.drawLit(model.mesh(), model.plan(), model, palette, new Matrix4f(), projection,
                    ModelLighting.preview(new Matrix4f()), null, appearance);
        } else {
            renderer.drawFlat(model.mesh(), model.plan(), palette, new Matrix4f(), projection,
                    new Vector4f(0.2f, 0.6f, 1f, 1f), appearance);
        }
        ByteBuffer px = BufferUtils.createByteBuffer(SIZE * SIZE * 4);
        glReadPixels(0, 0, SIZE, SIZE, GL_RGBA, GL_UNSIGNED_BYTE, px);
        int[] out = new int[SIZE * SIZE];
        for (int i = 0; i < out.length; i++) out[i] = px.getInt(i * 4);
        return out;
    }

    // --- masks -----------------------------------------------------------------------------------------

    /** A torso whose square is all "covered_shirt", and a head with "face" on three of its corners. */
    private static EntityGeometry masked() {
        return new ModelInCode().part("torso").square(0, -0.5f, -2, 0.5f).group("covered_shirt", 0, 1, 2, 3)
            .part("head").square(0, 0.6f, -2, 0.4f).group("face", 0, 1, 2).load();
    }

    private int primitives(UploadedModel model, JointPalette palette, ModelAppearance appearance) {
        int query = glGenQueries();
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glBeginQuery(GL_PRIMITIVES_GENERATED, query);
        renderer.drawFlat(model.mesh(), model.plan(), palette, new Matrix4f(), projection, new Vector4f(1), appearance);
        glEndQuery(GL_PRIMITIVES_GENERATED);
        int n = glGetQueryObjecti(query, GL_QUERY_RESULT);
        glDeleteQueries(query);
        return n;
    }

    @Test
    void hidingAGroupDrawsExactlyTheSurvivingTriangles() {
        EntityGeometry g = masked();
        UploadedModel model = UploadedModel.upload(g);
        try {
            JointPalette rest = ModelPoseSolver.pose(g, ClipLayers.REST, new Matrix4f(), 0f, 0f, null, new JointPalette());
            assertEquals(4, primitives(model, rest, null));
            assertEquals(4, primitives(model, rest, new ModelAppearance()));
            assertEquals(2, primitives(model, rest, new ModelAppearance().setHiddenGroups(List.of("covered_shirt"))),
                    "the covered square's two triangles are gone");
            assertEquals(3, primitives(model, rest, new ModelAppearance().setHiddenGroups(List.of("face"))));
            assertEquals(1, primitives(model, rest, new ModelAppearance().setKeptGroups(List.of("face"))));
            // And in pixels: the torso quad (left half of the frame) disappears.
            int[] all = drawAll(model, rest, null, false);
            int[] hidden = drawAll(model, rest, new ModelAppearance().setHiddenGroups(List.of("covered_shirt")), false);
            int left = SIZE / 2 * SIZE + 22;
            assertNotEquals(0, all[left]);
            assertEquals(0, hidden[left]);
        } finally {
            model.close();
        }
    }

    @Test
    void aMeshWithoutShapeKeysDrawsTheSame() {
        EntityGeometry g = squares(false);
        EntityGeometry plain = twoSquares().load();
        UploadedModel model = UploadedModel.upload(plain);
        try {
            assertTrue(!model.mesh().hasMorphs());
            JointPalette rest = ModelPoseSolver.pose(plain, ClipLayers.REST, new Matrix4f(), 0f, 0f, null,
                    new JointPalette());
            for (boolean lit : new boolean[]{false, true}) {
                int[] a = drawAll(model, rest, null, lit);
                assertTrue(java.util.Arrays.stream(a).anyMatch(px -> px != 0), "something was drawn (lit=" + lit + ")");
                int[] b = drawAll(model, rest, new ModelAppearance().setMorphWeights(new float[]{1f, 1f}), lit);
                assertArrayEquals(a, b, "weights mean nothing without shape keys (lit=" + lit + ")");
            }
        } finally {
            model.close();
        }
        // And a morphed mesh at its default weights draws the same as the plain one.
        UploadedModel morphed = UploadedModel.upload(g);
        UploadedModel unmorphed = UploadedModel.upload(plain);
        try {
            JointPalette rest = ModelPoseSolver.pose(g, ClipLayers.REST, new Matrix4f(), 0f, 0f, null, new JointPalette());
            assertArrayEquals(drawAll(unmorphed, rest, null, true), drawAll(morphed, rest, null, true));
        } finally {
            morphed.close();
            unmorphed.close();
        }
    }
}
