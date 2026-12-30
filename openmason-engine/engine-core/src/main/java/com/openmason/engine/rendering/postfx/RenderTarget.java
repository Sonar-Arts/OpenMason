package com.openmason.engine.rendering.postfx;

import com.openmason.engine.cenda.NativeApi;
import com.openmason.engine.rendering.CendaRender;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;

import static org.lwjgl.opengl.GL11.GL_RGBA8;

/**
 * An offscreen framebuffer with a colour texture and maybe a depth texture ({@code mpo_target}): colour is sampled linearly,
 * depth to the nearest. GL thread only.
 */
public class RenderTarget {

    private static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT;

    private MemorySegment target;
    private int fboId;
    private int colorTexture;
    private int depthTexture;
    private int width;
    private int height;

    public RenderTarget(int width, int height, boolean withDepthTexture) {
        this(width, height, withDepthTexture, GL_RGBA8);
    }

    /**
     * @param colorInternalFormat e.g. {@code GL_RGBA8}, or {@code GL_RGBA16F} for a buffer
     *                            that holds HDR or premultiplied values without banding
     */
    public RenderTarget(int width, int height, boolean withDepthTexture, int colorInternalFormat) {
        MasonPost.API.require();
        CendaRender.requireGl();
        try {
            target = MasonPost.made((MemorySegment) MasonPost.TARGET_CREATE.invokeExact(width, height, colorInternalFormat,
                withDepthTexture ? 1 : 0));
            read();
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    private void read() throws Throwable {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment state = arena.allocate(20, 4);
            MasonPost.checked((int) MasonPost.TARGET_GET.invokeExact(target, state));
            fboId = state.get(I32, 0);
            colorTexture = state.get(I32, 4);
            depthTexture = state.get(I32, 8);
            width = state.get(I32, 12);
            height = state.get(I32, 16);
        }
    }

    /** Binds this framebuffer and sets the viewport to its dimensions. */
    public void bind() {
        try {
            MasonPost.TARGET_BIND.invokeExact(target);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** Recreates the attachments at a new size. No-op if the size is unchanged or invalid. */
    public void resize(int newWidth, int newHeight) {
        if (newWidth == width && newHeight == height) return;
        try {
            MasonPost.checked((int) MasonPost.TARGET_RESIZE.invokeExact(target, newWidth, newHeight));
            read();
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    public int getFboId() {
        return fboId;
    }

    public int getColorTexture() {
        return colorTexture;
    }

    /** The depth texture, 0 if this target was created without one. */
    public int getDepthTexture() {
        return depthTexture;
    }

    public int getWidth() {
        return width;
    }

    public int getHeight() {
        return height;
    }

    public void cleanup() {
        try {
            MasonPost.TARGET_DESTROY.invokeExact(target);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
        target = MemorySegment.NULL;
        fboId = colorTexture = depthTexture = 0;
    }
}
