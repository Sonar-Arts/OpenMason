package com.openmason.engine.modeling.uv;

import org.lwjgl.BufferUtils;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.nio.ByteBuffer;

import static org.lwjgl.opengl.GL11.*;

/** Reads and writes the GL textures materials draw with. GL thread. */
public final class TextureGPUOperations {

    private static final Logger logger = LoggerFactory.getLogger(TextureGPUOperations.class);

    private TextureGPUOperations() {
    }

    public static void updateTextureRegion(int targetTextureId, int x, int y,
                                     int width, int height, byte[] rgbaBytes) {
        if (targetTextureId <= 0 || rgbaBytes == null || rgbaBytes.length == 0) {
            return;
        }

        ByteBuffer buffer = BufferUtils.createByteBuffer(rgbaBytes.length);
        buffer.put(rgbaBytes);
        buffer.flip();

        glBindTexture(GL_TEXTURE_2D, targetTextureId);
        glTexSubImage2D(GL_TEXTURE_2D, 0, x, y, width, height,
                        GL_RGBA, GL_UNSIGNED_BYTE, buffer);
        glBindTexture(GL_TEXTURE_2D, 0);
    }

    public static byte[] readTexturePixels(int gpuTextureId) {
        if (gpuTextureId <= 0) {
            return null;
        }

        glBindTexture(GL_TEXTURE_2D, gpuTextureId);
        int width = glGetTexLevelParameteri(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH);
        int height = glGetTexLevelParameteri(GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT);

        if (width <= 0 || height <= 0) {
            glBindTexture(GL_TEXTURE_2D, 0);
            return null;
        }

        ByteBuffer buffer = BufferUtils.createByteBuffer(width * height * 4);
        glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, buffer);
        glBindTexture(GL_TEXTURE_2D, 0);

        byte[] pixels = new byte[width * height * 4];
        buffer.get(pixels);
        return pixels;
    }

    public static int[] getTextureDimensions(int gpuTextureId) {
        if (gpuTextureId <= 0) {
            return null;
        }

        glBindTexture(GL_TEXTURE_2D, gpuTextureId);
        int width = glGetTexLevelParameteri(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH);
        int height = glGetTexLevelParameteri(GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT);
        glBindTexture(GL_TEXTURE_2D, 0);

        if (width <= 0 || height <= 0) {
            return null;
        }
        return new int[]{width, height};
    }

    /** A new solid grey texture, or 0 on failure. */
    public static int createBlank(int width, int height) {
        try {
            int texId = glGenTextures();
            glBindTexture(GL_TEXTURE_2D, texId);
            ByteBuffer pixels = BufferUtils.createByteBuffer(width * height * 4);
            for (int i = 0; i < width * height; i++) {
                pixels.put((byte) 192).put((byte) 192).put((byte) 192).put((byte) 255);
            }
            pixels.flip();
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            glBindTexture(GL_TEXTURE_2D, 0);
            return texId;
        } catch (Exception e) {
            logger.error("Failed to create blank GPU texture {}x{}", width, height, e);
            return 0;
        }
    }
}
