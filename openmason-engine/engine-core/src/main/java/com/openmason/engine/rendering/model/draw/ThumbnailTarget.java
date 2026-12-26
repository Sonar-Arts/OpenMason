package com.openmason.engine.rendering.model.draw;

import com.openmason.engine.cenda.NativeApi;

import java.lang.foreign.MemorySegment;
import java.lang.invoke.MethodHandle;

import static com.openmason.engine.rendering.model.draw.ModelDraw.*;

/**
 * An offscreen colour and depth target ({@code mmd_target}) for pictures of models and blocks: a preview, or a page of
 * icons, one cell each. The picture is RGBA8 on transparent, its bottom row first. GL thread only.
 */
public final class ThumbnailTarget implements AutoCloseable {

    private static final MethodHandle CREATE = maker("mmd_target_create");
    private static final MethodHandle DESTROY = destroyer("mmd_target_destroy");
    private static final MethodHandle BEGIN = status("mmd_target_begin", ADDR, I32, I32, I32, I32, I32, I32);
    private static final MethodHandle END = status("mmd_target_end", ADDR);
    private static final MethodHandle TEXTURE = status("mmd_target_texture", ADDR);

    private MemorySegment ptr;
    private int width, height;

    public ThumbnailTarget() {
        API.require();
        try {
            ptr = made((MemorySegment) CREATE.invokeExact());
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** {@link #draw(int, int, int, int, int, int, Runnable)} over all of a {@code width} x {@code height} target. */
    public void draw(int width, int height, Runnable content) {
        draw(width, height, 0, 0, width, height, content);
    }

    /**
     * Runs {@code content} with the cell bound: viewport and scissor on it, cleared to transparent, depth test on, no
     * blending. The host's framebuffer, viewport, scissor, clear colour, colour mask, depth and blend state come back
     * after, even when it throws; what else the content binds is its own to put back.
     *
     * @param width  of the whole target; another size than before loses what it held
     * @param x      the cell's left edge
     * @param y      the cell's lower edge
     */
    public void draw(int width, int height, int x, int y, int cellWidth, int cellHeight, Runnable content) {
        requireGl();
        try {
            check((int) BEGIN.invokeExact(live(), width, height, x, y, cellWidth, cellHeight));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
        this.width = width;
        this.height = height;
        try {
            content.run();
        } finally {
            try {
                check((int) END.invokeExact(live()));
            } catch (Throwable t) {
                throw NativeApi.rethrow(t);
            }
        }
    }

    /** The GL texture; 0 before the first {@link #draw}. */
    public int texture() {
        try {
            return (int) TEXTURE.invokeExact(live());
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    public int width() {
        return width;
    }

    public int height() {
        return height;
    }

    private MemorySegment live() {
        if (ptr == null) throw new IllegalStateException("the thumbnail target is closed");
        return ptr;
    }

    @Override
    public void close() {
        if (ptr == null) return;
        try {
            DESTROY.invokeExact(ptr);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        } finally {
            ptr = null;
        }
    }
}
