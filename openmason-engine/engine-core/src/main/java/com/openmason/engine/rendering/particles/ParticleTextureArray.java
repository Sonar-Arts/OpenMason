package com.openmason.engine.rendering.particles;

import com.openmason.engine.diagnostics.GpuMemoryTracker;
import com.openmason.engine.rendering.CendaRender;
import com.openmason.engine.rendering.particles.wire.ParticleApi;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.util.Collection;
import java.util.Objects;

import static org.lwjgl.opengl.GL11C.glDeleteTextures;

/**
 * Every particle sprite texture on the GPU as one {@code GL_TEXTURE_2D_ARRAY}: one sprite or flipbook frame per
 * layer, all {@link ParticleSpriteLayout#cellSize()} square, mip-mapped, premultiplied. A particle's frame code is
 * its layer index, so any mix of textured effects still draws in the renderer's single call.
 *
 * <pre>{@code
 * ParticleTextureArray sprites = ParticleTextureArray.build(library.effects(), loader, 64);
 * frame.sprites = sprites;          // the renderer binds it; the system resolves names to layers from it
 * ...
 * sprites.close();
 * }</pre>
 *
 * Effects added later need a new array (build one, swap {@code frame.sprites}, close the old one): their
 * particles show the missing-texture checker until then. Charged to {@link GpuMemoryTracker.Category#PARTICLES}.
 * Render-thread only.
 */
public final class ParticleTextureArray implements AutoCloseable {

    private final ParticleSpriteLayout layout;
    private int texture;
    private long trackedBytes;

    private ParticleTextureArray(ParticleSpriteLayout layout) {
        this.layout = layout;
        if (layout.layerCount() == 0) {
            return; // nothing to sample: the renderer binds its own white layer
        }
        CendaRender.requireGl();
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment out = arena.allocate(ParticleApi.I32);
            ParticleApi.check((int) ParticleApi.SPRITES_UPLOAD.invokeExact(layout.handle, out));
            texture = out.get(ParticleApi.I32, 0);
        } catch (Throwable t) {
            throw ParticleApi.rethrow(t);
        }
        trackedBytes = bytesFor(layout.cellSize(), layout.layerCount());
        GpuMemoryTracker.getInstance().track(GpuMemoryTracker.Category.PARTICLES, trackedBytes);
    }

    /** Uploads a packed layout. */
    public static ParticleTextureArray upload(ParticleSpriteLayout layout) {
        return new ParticleTextureArray(Objects.requireNonNull(layout, "layout"));
    }

    /** Packs and uploads every texture {@code effects} reference (see {@link ParticleSpriteLayout#pack}). */
    public static ParticleTextureArray build(Collection<ParticleEffect> effects, ParticleSpriteLoader loader,
                                             int cellSize) {
        return upload(ParticleSpriteLayout.pack(effects, loader, cellSize));
    }

    /** GPU bytes of a full mip chain of {@code layers} RGBA8 layers of {@code cell²}. */
    static long bytesFor(int cell, int layers) {
        long total = 0;
        for (int s = cell; ; s = Math.max(1, s / 2)) {
            total += (long) s * s * 4 * layers;
            if (s == 1) {
                return total;
            }
        }
    }

    public ParticleSpriteLayout layout() { return layout; }

    /** The GL texture name ({@code GL_TEXTURE_2D_ARRAY}), 0 when no sprite was packed or after {@link #close()}. */
    public int texture() { return texture; }

    public int layerCount() { return layout.layerCount(); }

    /** Mip levels in the chain (level 0 included). */
    public int mipLevels() { return 32 - Integer.numberOfLeadingZeros(layout.cellSize()); }

    /** GPU bytes held (all layers, all mips). */
    public long gpuBytes() { return trackedBytes; }

    @Override
    public void close() {
        if (texture != 0) {
            glDeleteTextures(texture);
            texture = 0;
        }
        if (trackedBytes != 0) {
            GpuMemoryTracker.getInstance().untrack(GpuMemoryTracker.Category.PARTICLES, trackedBytes);
            trackedBytes = 0;
        }
    }
}
