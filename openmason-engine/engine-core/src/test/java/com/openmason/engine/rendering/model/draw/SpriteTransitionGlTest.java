package com.openmason.engine.rendering.model.draw;

import com.openmason.engine.entity.model.EntityAsset;
import com.openmason.engine.entity.model.EntityGeometry;
import com.openmason.engine.entity.model.EntityModelLoader;
import com.openmason.engine.entity.model.EntityModelSource;
import com.openmason.engine.rendering.gl.NativePassCheck;
import com.openmason.engine.rendering.lighting.MasonLights;
import com.openmason.engine.rendering.sprite.SpriteMeshOmo;
import com.openmason.engine.rendering.sprite.SpriteMesher;
import com.openmason.engine.rendering.sprite.SpriteTransition;
import com.openmason.engine.rig.JointPalette;
import org.joml.Matrix4f;
import org.joml.Vector3f;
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
import static org.lwjgl.opengl.GL33C.*;

/**
 * A sprite transition through the whole path - native mesh and picture, {@code .omo}, loader, model pass - looked at from
 * the front, texel by texel, at many times, against the rule written out in Java. Opt in with {@code -Dopenmason.model.gl=true}.
 */
class SpriteTransitionGlTest {

    private static final int N = 16, CELL = 8, SIZE = N * CELL;
    private static final float LENGTH = 0.4f;

    @Test
    void everyTexelShowsWhatItsTimeSays() throws Exception {
        assumeTrue(Boolean.getBoolean("openmason.model.gl"), "opt in with -Dopenmason.model.gl=true");
        assumeTrue(SpriteMesher.isAvailable(), "native sprite mesher unavailable");
        assertTrue(glfwInit(), "GLFW display unavailable");
        glfwDefaultWindowHints();
        glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
        glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
        glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);
        long window = glfwCreateWindow(16, 16, "Sprite transition test", 0, 0);
        assertNotEquals(0, window);
        glfwMakeContextCurrent(window);
        GL.createCapabilities();
        NativePassCheck nativePasses = NativePassCheck.start();
        ModelRenderer renderer = new ModelRenderer();
        renderer.initialize();
        ThumbnailTarget target = new ThumbnailTarget();

        Random random = new Random(5);
        int[] from = sprite(random), to = sprite(random);
        float[] starts = new float[N * N];
        for (int i = 0; i < starts.length; i++) starts[i] = random.nextFloat() * (1 - LENGTH);
        SpriteTransition made = SpriteMesher.transition(from, N, N, to, N, N, starts, LENGTH,
            SpriteMesher.Params.voxelCompatible());
        byte[] omo = SpriteMeshOmo.build(made.mesh(), SpriteMeshOmo.png(made.picture(), N, 3 * N), "turning");
        EntityGeometry geometry = EntityModelLoader.build(EntityModelSource.modelOnly("test", omo))
            .geometryFor(EntityAsset.DEFAULT_VARIANT);
        UploadedModel model = UploadedModel.upload(geometry);

        // The canvas fills the picture: its cells run from +8.5 to -7.5 of X and from -8.5 to 7.5 of Y about the lift.
        float p = SpriteMesher.PIXEL_SIZE, x = 0.5f * p, y = SpriteMesher.LIFT - 0.5f * p;
        Matrix4f front = new Matrix4f().lookAt(x, y, -1, x, y, 0, 0, 1, 0);
        Matrix4f flat = new Matrix4f().ortho(-8 * p, 8 * p, -8 * p, 8 * p, 0.1f, 2f);
        JointPalette rest = JointPalette.single(new Matrix4f());
        int shown = 0, hidden = 0, mixed = 0;
        for (int step = 0; step <= 40; step++) {
            float t = step / 40f;
            byte[] px = picture(target, renderer, model, rest, front, flat, t);
            for (int row = 0; row < N; row++) {
                for (int col = 0; col < N; col++) {
                    int i = row * N + col;
                    float turned = Math.max(0, Math.min(1, (t - starts[i]) / LENGTH));
                    turned *= turned * (3 - 2 * turned);
                    if (Math.abs(turned - 0.5f) < 1e-3f) continue; // either side of the edge will do
                    int a = from[i], b = to[i];
                    int at = ((N - 1 - row) * CELL + CELL / 2) * SIZE + col * CELL + CELL / 2;
                    String where = "texel " + col + "," + row + " at " + t;
                    if (a == 0 || b == 0) {
                        int only = turned >= 0.5f ? b : a;
                        if (only == 0) hidden++; else shown++;
                        assertPixel(px, at, only, only, 0, where);
                    } else {
                        mixed++;
                        assertPixel(px, at, a, b, turned, where);
                    }
                }
            }
        }
        assertTrue(shown > 500 && hidden > 500 && mixed > 1000, shown + " shown, " + hidden + " hidden, " + mixed + " mixed");

        model.close();
        renderer.cleanup();
        target.close();
        MasonLights.Block.shared().close();
        int error = glGetError();
        nativePasses.stop();
        GL.setCapabilities(null);
        glfwDestroyWindow(window);
        glfwTerminate();
        assertEquals(GL_NO_ERROR, error);
        nativePasses.assertClean();
    }

    private static int[] sprite(Random random) {
        int[] argb = new int[N * N];
        for (int i = 0; i < argb.length; i++) argb[i] = random.nextInt(3) == 0 ? 0 : 0xFF000000 | random.nextInt(1 << 24);
        return argb;
    }

    /** Lit so that a front face has exactly the colour of its texture. */
    private static byte[] picture(ThumbnailTarget target, ModelRenderer renderer, UploadedModel model, JointPalette rest,
                                  Matrix4f view, Matrix4f projection, float t) {
        ByteBuffer px = BufferUtils.createByteBuffer(SIZE * SIZE * 4);
        ModelLighting light = new ModelLighting(1f, new Vector3f(0, 0, -1), 1f, 0f, false, new Vector3f(), new Vector3f(1));
        target.draw(SIZE, SIZE, () -> {
            renderer.drawLit(model.mesh(), model.plan(), model, rest, view, projection, light, null,
                new ModelRenderer.Extras(null, null, null, false, t));
            glReadPixels(0, 0, SIZE, SIZE, GL_RGBA, GL_UNSIGNED_BYTE, px);
        });
        byte[] out = new byte[px.capacity()];
        px.get(out);
        return out;
    }

    private static void assertPixel(byte[] px, int at, int from, int to, float turned, String where) {
        for (int c = 0; c < 4; c++) {
            int shift = c == 3 ? 24 : 16 - 8 * c;
            float want = (from >>> shift & 255) * (1 - turned) + (to >>> shift & 255) * turned;
            assertEquals(want, px[at * 4 + c] & 255, 2.1f, where + " channel " + c);
        }
    }
}
