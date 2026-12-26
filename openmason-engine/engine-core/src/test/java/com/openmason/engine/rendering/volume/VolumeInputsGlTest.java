package com.openmason.engine.rendering.volume;

import com.openmason.engine.rendering.CendaRender;
import com.openmason.engine.rendering.RenderOrigin;
import com.openmason.engine.rendering.gl.NativePassCheck;
import com.openmason.engine.rendering.volume.frozen.FrozenCloudNoise;
import org.junit.jupiter.api.AfterEach;
import org.junit.jupiter.api.BeforeEach;
import org.junit.jupiter.api.Test;
import org.lwjgl.BufferUtils;
import org.lwjgl.opengl.GL;

import java.nio.ByteBuffer;
import java.nio.FloatBuffer;
import java.util.List;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertNotEquals;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;
import static org.lwjgl.glfw.GLFW.*;
import static org.lwjgl.opengl.GL33.*;

/**
 * The volume inputs ({@code mvi_*}, #185) on a real context: noise volumes hold what the Java upload held in every mip,
 * a streamed map shows its window's cells wherever it has been, a column cache puts each column's value on its texel,
 * lets a later pass read an earlier one with its mips, and draws a slow grid again when the render origin steps. Needs a
 * display: opt in with {@code -Dopenmason.volume.gl=true}.
 */
class VolumeInputsGlTest {

    private long window;
    private NativePassCheck nativePasses;

    @BeforeEach
    void createContext() {
        assumeTrue(Boolean.getBoolean("openmason.volume.gl"), "opt in with -Dopenmason.volume.gl=true");
        assumeTrue(CendaRender.isAvailable(), () -> "Cenda render unavailable: " + CendaRender.unavailableReason());
        assertTrue(glfwInit(), "GLFW display unavailable");
        glfwDefaultWindowHints();
        glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
        glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
        glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);
        window = glfwCreateWindow(16, 16, "Volume inputs test", 0, 0);
        assertNotEquals(0, window);
        glfwMakeContextCurrent(window);
        GL.createCapabilities();
        nativePasses = NativePassCheck.start();
        // A host's state that would break uploads and draws which trusted the defaults.
        glPixelStorei(GL_UNPACK_ROW_LENGTH, 5);
        glPixelStorei(GL_UNPACK_SKIP_ROWS, 2);
        glEnable(GL_SCISSOR_TEST);
        glScissor(0, 0, 1, 1);
        glEnable(GL_BLEND);
        glBlendFunc(GL_ZERO, GL_ONE);
    }

    @AfterEach
    void destroyContext() {
        if (window == 0) return;
        assertEquals(GL_NO_ERROR, glGetError());
        RenderOrigin.reset();
        nativePasses.stop();
        glfwDestroyWindow(window);
        window = 0;
        nativePasses.assertClean();
    }

    @Test
    void noiseVolumesHoldWhatTheJavaUploadHeld() {
        int size = 16;
        try (NoiseVolumes noise = new NoiseVolumes(size, size, 32)) {
            glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
            glPixelStorei(GL_UNPACK_SKIP_ROWS, 0);
            glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
            glPixelStorei(GL_PACK_ALIGNMENT, 1);
            byte[] shape = FrozenCloudNoise.shape(size);
            int old = glGenTextures();
            glBindTexture(GL_TEXTURE_3D, old);
            ByteBuffer texels = BufferUtils.createByteBuffer(shape.length).put(shape).flip();
            glTexImage3D(GL_TEXTURE_3D, 0, GL_RG8, size, size, size, 0, GL_RG, GL_UNSIGNED_BYTE, texels);
            glGenerateMipmap(GL_TEXTURE_3D);
            for (int level = 0, n = size; n > 0; level++, n /= 2) {
                ByteBuffer expected = BufferUtils.createByteBuffer(n * n * n * 2);
                ByteBuffer actual = BufferUtils.createByteBuffer(n * n * n * 2);
                glBindTexture(GL_TEXTURE_3D, old);
                glGetTexImage(GL_TEXTURE_3D, level, GL_RG, GL_UNSIGNED_BYTE, expected);
                glBindTexture(GL_TEXTURE_3D, noise.shape());
                glGetTexImage(GL_TEXTURE_3D, level, GL_RG, GL_UNSIGNED_BYTE, actual);
                assertEquals(expected, actual, "shape mip " + level);
            }
            glDeleteTextures(old);
            assertEquals(FrozenCloudNoise.mean(FrozenCloudNoise.detail(size)), noise.detailMean(), 0f);
            float[] curl = FrozenCloudNoise.curl(32);
            FloatBuffer held = BufferUtils.createFloatBuffer(curl.length);
            glBindTexture(GL_TEXTURE_2D, noise.curl());
            glGetTexImage(GL_TEXTURE_2D, 0, GL_RG, GL_FLOAT, held);
            for (int i = 0; i < curl.length; i++) assertEquals(curl[i], held.get(i), 1e-3f);
        }
    }

    @Test
    void aStreamedMapShowsItsWindow() {
        int size = 32;
        long far = 1L << 40;
        try (StreamedMap map = StreamedMap.window(size, StreamedMap.Format.RGBA8, StreamedMap.Format.RG16F)) {
            long[][] path = {{0, 0}, {5, -3}, {4, 20}, {far, far}, {far - 7, far + 30}};
            for (long[] to : path) {
                map.move(to[0], to[1], cells -> {
                    var ints = cells.ints(0);
                    var floats = cells.floats(1);
                    for (int z = 0; z < cells.height(); z++) {
                        for (int x = 0; x < cells.width(); x++) {
                            ints.put(packed(cells.x() + x, cells.z() + z));
                            floats.put((cells.x() + x) & 1023).put((cells.z() + z) & 1023);
                        }
                    }
                });
                ByteBuffer held = BufferUtils.createByteBuffer(size * size * 4);
                glBindTexture(GL_TEXTURE_2D, map.texture(0));
                glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, held);
                FloatBuffer heldFloats = BufferUtils.createFloatBuffer(size * size * 2);
                glBindTexture(GL_TEXTURE_2D, map.texture(1));
                glGetTexImage(GL_TEXTURE_2D, 0, GL_RG, GL_FLOAT, heldFloats);
                for (long z = to[1]; z < to[1] + size; z++) {
                    for (long x = to[0]; x < to[0] + size; x++) {
                        int at = (int) (Math.floorMod(z, size) * (long) size + Math.floorMod(x, size));
                        assertEquals(packed(x, z), held.getInt(at * 4));
                        assertEquals((float) (x & 1023), heldFloats.get(at * 2));
                        assertEquals((float) (z & 1023), heldFloats.get(at * 2 + 1));
                    }
                }
            }
        }
    }

    private static int packed(long x, long z) {
        return (int) (x * 73856093L ^ z * 19349663L);
    }

    @Test
    void aColumnCacheResolvesEveryGridAndReadsItsOwnPasses() {
        int n = 32;
        String first = """
            uniform vec2 uShift;
            void volColumn(vec2 xz, ivec2 texel, out vec4 c0, out vec4 c1, out vec4 c2, out vec4 c3) {
                c0 = vec4(xz + uShift, vec2(texel));
                c1 = vec4(float(texel.x & 1), 0.0, 0.0, 1.0);
            }
            """;
        String second = """
            uniform sampler2D uFirst;
            uniform sampler2D uMips;
            void volColumn(vec2 xz, ivec2 texel, out vec4 c0, out vec4 c1, out vec4 c2, out vec4 c3) {
                c0 = texelFetch(uFirst, texel, 0) - vec4(xz, vec2(texel));
                c1 = vec4(texelFetch(uMips, texel / 4, 2).r);
            }
            """;
        var rgba = StreamedMap.Format.RGBA16F;
        try (ColumnCache cache = new ColumnCache(n, List.of(new ColumnCache.Grid(2f, 4, 1), new ColumnCache.Grid(8f, 4, 100)),
                List.of(new ColumnCache.Pass(first, List.of(new ColumnCache.Target(rgba, 0, 3), new ColumnCache.Target(rgba, 2, 4))),
                    new ColumnCache.Pass(second, List.of(new ColumnCache.Target(rgba, 0, -1),
                        new ColumnCache.Target(StreamedMap.Format.R8, 0, -1)))))) {
            RenderOrigin.reset();
            assertEquals(3, frame(cache, 10f, -5f, 0f));
            FloatBuffer columns = read(cache.texture(0), n);
            for (int g = 0; g < 2; g++) {
                float texel = g == 0 ? 2f : 8f;
                for (int z = 0; z < n; z += 7) {
                    for (int x = 0; x < n; x += 5) {
                        int at = (z * 2 * n + g * n + x) * 4;
                        assertEquals(cache.cornerX(g) + (x + 0.5f) * texel, columns.get(at), 0.1f);
                        assertEquals(cache.cornerZ(g) + (z + 0.5f) * texel, columns.get(at + 1), 0.1f);
                    }
                }
            }
            FloatBuffer difference = read(cache.texture(2), n);
            FloatBuffer blurred = read(cache.texture(3), n);
            for (int i = 0; i < 2 * n * n; i++) {
                assertEquals(0f, difference.get(i * 4), 0.1f);
                assertEquals(0f, difference.get(i * 4 + 2), 0f);
                assertEquals(0.5f, blurred.get(i * 4), 1f / 255f);
            }

            // The far grid rests while it stays where it is, whatever the near one shows by now ...
            assertEquals(1, frame(cache, 11f, -5f, 1000f));
            FloatBuffer resting = read(cache.texture(0), n);
            assertEquals(columns.get(n * 4), resting.get(n * 4), 0f);
            assertEquals(columns.get(0) + 1000f, resting.get(0), 1f);
            // ... and is drawn again when the origin steps under it.
            RenderOrigin.update(70.0, 0.0, 0.0);
            assertEquals(3, frame(cache, 11f, -5f, 500f));
            assertEquals(columns.get(n * 4) + 500f, read(cache.texture(0), n).get(n * 4), 1f);
        }
    }

    private static int frame(ColumnCache cache, float x, float z, float shift) {
        int due = cache.place(x, z);
        cache.program(0).bind();
        cache.program(0).setVec2("uShift", new org.joml.Vector2f(shift, 0f));
        cache.program(1).bind();
        cache.program(1).setInt("uFirst", 3);
        cache.program(1).setInt("uMips", 4);
        glUseProgram(0);
        cache.draw();
        return due;
    }

    private static FloatBuffer read(int texture, int n) {
        FloatBuffer out = BufferUtils.createFloatBuffer(2 * n * n * 4);
        glBindTexture(GL_TEXTURE_2D, texture);
        glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_FLOAT, out);
        return out;
    }
}
