package com.openmason.engine.rendering.postfx;

import com.openmason.engine.abi.PostAbi;
import com.openmason.engine.abi.PostAbi.mpo_target_state;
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
        target = MasonPost.made(PostAbi.mpo_target_create(width, height, colorInternalFormat,
            withDepthTexture ? 1 : 0));
        read();
    }

    private void read() {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment state = arena.allocate(20, 4);
            MasonPost.checked(PostAbi.mpo_target_get(target, state));
            fboId = mpo_target_state.get_framebuffer(state);
            colorTexture = mpo_target_state.get_color(state);
            depthTexture = mpo_target_state.get_depth(state);
            width = mpo_target_state.get_width(state);
            height = mpo_target_state.get_height(state);
        }
    }

    /** Binds this framebuffer and sets the viewport to its dimensions. */
    public void bind() {
        PostAbi.mpo_target_bind(target);
    }

    /** Recreates the attachments at a new size. No-op if the size is unchanged or invalid. */
    public void resize(int newWidth, int newHeight) {
        if (newWidth == width && newHeight == height) return;
        MasonPost.checked(PostAbi.mpo_target_resize(target, newWidth, newHeight));
        read();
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
        PostAbi.mpo_target_destroy(target);
        target = MemorySegment.NULL;
        fboId = colorTexture = depthTexture = 0;
    }
}
