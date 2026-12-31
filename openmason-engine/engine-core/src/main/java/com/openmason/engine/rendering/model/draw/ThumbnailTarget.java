package com.openmason.engine.rendering.model.draw;

import com.openmason.engine.abi.ModelDrawAbi;

import java.lang.foreign.MemorySegment;

import static com.openmason.engine.rendering.model.draw.ModelDraw.*;

/**
 * An offscreen colour and depth target ({@code mmd_target}) for pictures of models and blocks: a preview, or a page of
 * icons, one cell each. The picture is RGBA8 on transparent, its bottom row first. GL thread only.
 */
public final class ThumbnailTarget implements AutoCloseable {

    private MemorySegment ptr;
    private int width, height;

    public ThumbnailTarget() {
        API.require();
        ptr = made(ModelDrawAbi.mmd_target_create());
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
        check(ModelDrawAbi.mmd_target_begin(live(), width, height, x, y, cellWidth, cellHeight));
        this.width = width;
        this.height = height;
        try {
            content.run();
        } finally {
            check(ModelDrawAbi.mmd_target_end(live()));
        }
    }

    /** The GL texture; 0 before the first {@link #draw}. */
    public int texture() {
        return ModelDrawAbi.mmd_target_texture(live());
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
            ModelDrawAbi.mmd_target_destroy(ptr);
        } finally {
            ptr = null;
        }
    }
}
