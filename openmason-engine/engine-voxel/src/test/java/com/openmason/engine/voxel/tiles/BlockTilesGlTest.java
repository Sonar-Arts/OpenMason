package com.openmason.engine.voxel.tiles;

import com.openmason.engine.diagnostics.GpuMemoryTracker;
import com.openmason.engine.voxel.terrain.NativePassCheck;
import org.junit.jupiter.api.AfterEach;
import org.junit.jupiter.api.BeforeEach;
import org.junit.jupiter.api.Test;
import org.lwjgl.BufferUtils;
import org.lwjgl.opengl.GL;

import java.nio.ByteBuffer;
import java.util.Arrays;

import static org.junit.jupiter.api.Assertions.assertArrayEquals;
import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertNotEquals;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;
import static org.lwjgl.glfw.GLFW.*;
import static org.lwjgl.opengl.GL33C.*;

/** The texture on a real GL context, junk bound around it (opt in with {@code -Dopenmason.mms.gl=true}). */
class BlockTilesGlTest {

    private long window;
    private NativePassCheck nativePasses;

    @BeforeEach
    void createContext() {
        assumeTrue(Boolean.getBoolean("openmason.mms.gl"), "opt in with -Dopenmason.mms.gl=true");
        assertTrue(glfwInit(), "GLFW display unavailable");
        glfwDefaultWindowHints();
        glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
        glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
        glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);
        window = glfwCreateWindow(16, 16, "block tiles test", 0, 0);
        assertNotEquals(0, window);
        glfwMakeContextCurrent(window);
        GL.createCapabilities();
        nativePasses = NativePassCheck.start();
    }

    @AfterEach
    void destroyContext() {
        if (window == 0) return;
        nativePasses.stop();
        glfwDestroyWindow(window);
        window = 0;
        nativePasses.assertClean();
    }

    private static boolean fill(BlockTiles tiles, int... colors) {
        tiles.begin();
        int[] argb = new int[16 * 16];
        for (int i = 0; i < colors.length; i++) {
            Arrays.fill(argb, colors[i]);
            argb[17] = 0x7F010203;
            int layer = tiles.layer(tiles.image(argb, 16, 16));
            tiles.faces(i, null, new int[] {layer, layer, layer, layer, layer, layer});
        }
        return tiles.commit();
    }

    @Test
    void theTextureHoldsTheLayersAndStaysTheSameOne() {
        int junk = glGenTextures(), buffer = glGenBuffers();
        glBindTexture(GL_TEXTURE_2D_ARRAY, junk);
        glBindBuffer(GL_PIXEL_UNPACK_BUFFER, buffer);
        glPixelStorei(GL_UNPACK_ROW_LENGTH, 5);
        glPixelStorei(GL_UNPACK_IMAGE_HEIGHT, 7);
        long before = GpuMemoryTracker.getInstance().getBytes(GpuMemoryTracker.Category.TEXTURE_ATLAS);
        BlockTiles tiles = new BlockTiles(16);
        fill(tiles, 0xFF102030, 0xFF405060, 0xFF708090);
        int texture = tiles.texture();
        assertEquals(before + 3 * 4 * (256 + 64 + 16 + 4 + 1),
            GpuMemoryTracker.getInstance().getBytes(GpuMemoryTracker.Category.TEXTURE_ATLAS));
        assertEquals(junk, glGetInteger(GL_TEXTURE_BINDING_2D_ARRAY));
        assertEquals(buffer, glGetInteger(GL_PIXEL_UNPACK_BUFFER_BINDING));
        assertEquals(5, glGetInteger(GL_UNPACK_ROW_LENGTH));
        assertEquals(7, glGetInteger(GL_UNPACK_IMAGE_HEIGHT));
        assertTexture(tiles);

        assertTrue(fill(tiles, 0xFF102030, 0xFF102030, 0xFF405060, 0xFFABCDEF, 0xFF708090), "block 1 shares layer 0 now");
        assertEquals(texture, tiles.texture());
        assertEquals(4, tiles.layerCount());
        assertTexture(tiles);
        tiles.close();
        assertEquals(before, GpuMemoryTracker.getInstance().getBytes(GpuMemoryTracker.Category.TEXTURE_ATLAS));
        assertEquals(GL_NO_ERROR, glGetError());
        glDeleteTextures(junk);
        glDeleteBuffers(buffer);
        glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
        glPixelStorei(GL_UNPACK_IMAGE_HEIGHT, 0);
    }

    private static void assertTexture(BlockTiles tiles) {
        int bound = glGetInteger(GL_TEXTURE_BINDING_2D_ARRAY);
        glBindTexture(GL_TEXTURE_2D_ARRAY, tiles.texture());
        ByteBuffer all = BufferUtils.createByteBuffer(tiles.layerCount() * 16 * 16 * 4);
        glGetTexImage(GL_TEXTURE_2D_ARRAY, 0, GL_RGBA, GL_UNSIGNED_BYTE, all);
        for (int i = 0; i < tiles.layerCount(); i++) {
            byte[] layer = new byte[16 * 16 * 4];
            all.get(i * layer.length, layer);
            assertArrayEquals(tiles.pixels(i), layer, "layer " + i);
        }
        assertEquals(1, glGetTexLevelParameteri(GL_TEXTURE_2D_ARRAY, 4, GL_TEXTURE_WIDTH), "mips down to a pixel");
        assertEquals(GL_NEAREST_MIPMAP_LINEAR, glGetTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER));
        assertEquals(GL_NEAREST, glGetTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER));
        assertEquals(GL_REPEAT, glGetTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S));
        assertEquals(GL_REPEAT, glGetTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T));
        glBindTexture(GL_TEXTURE_2D_ARRAY, bound);
    }
}
