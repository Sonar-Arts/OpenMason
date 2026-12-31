package com.openmason.engine.rendering.particles;

import com.openmason.engine.abi.ParticlesAbi;
import com.openmason.engine.cenda.NativeApi;
import com.openmason.engine.diagnostics.GpuMemoryTracker;
import com.openmason.engine.rendering.CendaRender;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;
import java.util.Collection;
import java.util.Objects;

import static org.lwjgl.opengl.GL11C.glDeleteTextures;

/**
 * Every particle texture on the GPU as one {@code GL_TEXTURE_2D_ARRAY} ({@code mfx_sprites}): one picture or flipbook frame per
 * layer, all of one square size, mip-mapped, premultiplied. So any mix of textured effects still draws in the renderer's single
 * call.
 *
 * <pre>{@code
 * frame.sprites = ParticleTextureArray.build(systems, 64);   // the renderer binds it and finds each texture's layer
 * ...
 * frame.sprites.close();
 * }</pre>
 *
 * The pictures come out of the systems' files. A name two of them give different pictures shows the first one's; one that no file
 * has shows a checker ({@link #problems}). Systems added later need a new array (build one, swap {@code frame.sprites}, close the
 * old one). Charged to {@link GpuMemoryTracker.Category#PARTICLES}. Render-thread only.
 */
public final class ParticleTextureArray implements AutoCloseable {

    /** Default edge of a layer in texels (enough for soft smoke, small for many layers). */
    public static final int DEFAULT_CELL_SIZE = 64;

    /** {@code mfx_sprites} */
    final MemorySegment sprites;
    private final int cell;
    private final int layers;
    private int texture;
    private long trackedBytes;

    /** Uploads what is in {@code sprites}, which this owns from now on. */
    ParticleTextureArray(MemorySegment sprites, int cell) {
        this.sprites = sprites;
        this.cell = cell;
        this.layers = ParticlesAbi.mfx_sprites_count(sprites);
        if (layers == 0) {
            return; // nothing to sample: the renderer binds its own white layer
        }
        CendaRender.requireGl();
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment out = arena.allocate(ValueLayout.JAVA_INT);
            ParticleApi.check(ParticlesAbi.mfx_sprites_upload(sprites, out));
            texture = out.get(ValueLayout.JAVA_INT, 0);
        }
        trackedBytes = bytesFor(cell, layers);
        GpuMemoryTracker.getInstance().track(GpuMemoryTracker.Category.PARTICLES, trackedBytes);
    }

    /** Uploads every texture {@code systems} show, scaled to {@code cell} texels square. */
    public static ParticleTextureArray build(Collection<FxSystem> systems, int cell) {
        MemorySegment sprites = create(cell);
        for (FxSystem fx : systems) {
            ParticleApi.check(ParticlesAbi.mfx_sprites_add_document(sprites, Objects.requireNonNull(fx, "fx").handle));
        }
        return new ParticleTextureArray(sprites, cell);
    }

    static MemorySegment create(int cell) {
        ParticleApi.require();
        return ParticleApi.owned(ParticlesAbi.mfx_sprites_create(cell), Arena.ofAuto(), ParticlesAbi::mfx_sprites_destroy);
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

    /** What is wrong with the pictures, a line each: missing or unreadable ones, different ones of one name. "" for nothing. */
    public String problems() {
        return NativeApi.text(ParticlesAbi.mfx_sprites_problems(sprites));
    }

    /** The GL texture name ({@code GL_TEXTURE_2D_ARRAY}), 0 when there is no picture or after {@link #close()}. */
    public int texture() { return texture; }
    public int layerCount() { return layers; }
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
