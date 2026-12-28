package com.openmason.engine.rendering.particles;

import com.openmason.engine.rendering.particles.wire.ParticleApi;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;
import java.util.ArrayList;
import java.util.Collection;
import java.util.IdentityHashMap;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Map;
import java.util.Objects;
import java.util.Set;

/**
 * The GL-free half of {@link ParticleTextureArray} ({@code mfx_sprites}): which sprite textures exist, which layer each
 * one gets, and the pixels of every layer, ready to upload.
 *
 * <p>Every sprite (and every flipbook frame) is one layer of a {@code cellSize × cellSize} array — there is no
 * authored atlas, and layers never bleed into each other under linear filtering or mip-mapping the way cells
 * of a packed 2D atlas do. Images of any size are resampled to the cell: an area average when shrinking, nearest
 * texel for whole-number enlargements (pixel art stays crisp), bilinear otherwise. Non-square images stretch to
 * the square cell (the particle quad is square). Pixels are stored <b>premultiplied</b>, so filtering and mips
 * never darken a sprite's edge with the colour of its transparent texels.
 *
 * <p>Layer order is the order names are first referenced, so the same effects always pack the same way.
 * Immutable.
 */
public final class ParticleSpriteLayout {

    private static final Logger LOG = LoggerFactory.getLogger(ParticleSpriteLayout.class);

    /** Default cell edge in texels (enough for soft smoke, small for many layers). */
    public static final int DEFAULT_CELL_SIZE = 64;
    /** Largest cell edge accepted. */
    public static final int MAX_CELL_SIZE = 1024;
    /** Most layers a layout may hold: frame codes at or above this are reserved for the procedural sprites. */
    public static final int MAX_LAYERS = 0xFFF0;

    final MemorySegment handle;
    private final int cellSize;
    private final List<String> names;
    private final List<String> missing;

    private ParticleSpriteLayout(MemorySegment handle, int cellSize, List<String> names, List<String> missing) {
        this.handle = handle;
        this.cellSize = cellSize;
        this.names = List.copyOf(names);
        this.missing = List.copyOf(missing);
    }

    /** A layout of no layers. */
    public static ParticleSpriteLayout empty() {
        return packNames(List.of(), name -> null, DEFAULT_CELL_SIZE);
    }

    /** Packs every texture {@code effects} (and their sub-emitter effects) reference. */
    public static ParticleSpriteLayout pack(Collection<ParticleEffect> effects, ParticleSpriteLoader loader,
                                            int cellSize) {
        return packNames(referencedTextures(effects), loader, cellSize);
    }

    /**
     * Packs {@code names} (duplicates ignored) at {@code cellSize}. Names the loader cannot supply (null or an
     * exception) are skipped and listed in {@link #missing()}; their particles show the missing-texture checker.
     */
    public static ParticleSpriteLayout packNames(Collection<String> names, ParticleSpriteLoader loader, int cellSize) {
        Objects.requireNonNull(loader, "loader");
        ParticleApi.require();
        MemorySegment handle;
        try {
            handle = ParticleApi.owned((MemorySegment) ParticleApi.SPRITES_CREATE.invokeExact(cellSize), Arena.ofAuto(),
                    ParticleApi.SPRITES_DESTROY);
        } catch (Throwable t) {
            throw ParticleApi.rethrow(t);
        }
        List<String> packed = new ArrayList<>();
        List<String> missing = new ArrayList<>();
        for (String name : new LinkedHashSet<>(names)) {
            ParticleImage image;
            try {
                image = loader.load(name);
            } catch (Exception e) {
                LOG.warn("particle sprite '{}' failed to load: {}", name, e.toString());
                image = null;
            }
            if (image == null) {
                missing.add(name);
                continue;
            }
            try (Arena arena = Arena.ofConfined()) {
                MemorySegment n = arena.allocateFrom(name), rgba = arena.allocateFrom(ParticleApi.I32, image.rgba());
                ParticleApi.check((int) ParticleApi.SPRITES_ADD.invokeExact(handle, n, image.width(), image.height(), rgba));
            } catch (Throwable t) {
                throw ParticleApi.rethrow(t);
            }
            packed.add(name);
        }
        if (!missing.isEmpty()) {
            LOG.warn("particle sprites missing (shown as a checker): {}", missing);
        }
        return new ParticleSpriteLayout(handle, cellSize, packed, missing);
    }

    /**
     * Every texture name a {@link ParticleEffect.Sprite#TEXTURE} effect in {@code effects} uses, following
     * sub-emitters, in first-use order without duplicates. Procedural effects contribute nothing even if they
     * keep names from an earlier texture setting.
     */
    public static List<String> referencedTextures(Collection<ParticleEffect> effects) {
        Set<String> out = new LinkedHashSet<>();
        Map<ParticleEffect, Boolean> seen = new IdentityHashMap<>();
        for (ParticleEffect e : effects) {
            collect(e, out, seen);
        }
        return List.copyOf(out);
    }

    private static void collect(ParticleEffect e, Set<String> out, Map<ParticleEffect, Boolean> seen) {
        if (seen.put(e, Boolean.TRUE) != null) {
            return;
        }
        if (e.sprite() == ParticleEffect.Sprite.TEXTURE) {
            out.addAll(e.textures());
        }
        for (ParticleEffect.SubEmitter s : e.subEmitters()) {
            collect(s.effect(), out, seen);
        }
    }

    /** The array layer holding {@code name}, or -1 when it is not packed. */
    public int layerOf(String name) {
        return names.indexOf(name);
    }

    public int cellSize() { return cellSize; }

    public int layerCount() { return names.size(); }

    /** Packed texture names in layer order. */
    public List<String> names() { return names; }

    /** Names that were asked for but could not be loaded. */
    public List<String> missing() { return missing; }

    /** Bytes of one layer's level-0 pixels. */
    public int layerBytes() { return cellSize * cellSize * 4; }

    /**
     * All layers' level-0 pixels back to back: premultiplied RGBA bytes, each layer {@code cellSize²} texels,
     * top row first.
     */
    byte[] pixels() {
        if (names.isEmpty()) {
            return new byte[0];
        }
        try {
            MemorySegment pixels = (MemorySegment) ParticleApi.SPRITES_PIXELS.invokeExact(handle);
            return pixels.reinterpret((long) layerBytes() * layerCount()).toArray(ValueLayout.JAVA_BYTE);
        } catch (Throwable t) {
            throw ParticleApi.rethrow(t);
        }
    }

    /** The premultiplied {@code 0xRRGGBBAA} texel at column {@code x}, row {@code y} (0 = top) of {@code layer}. */
    public int texel(int layer, int x, int y) {
        byte[] pixels = pixels();
        int o = layer * layerBytes() + (y * cellSize + x) * 4;
        return (pixels[o] & 0xFF) << 24 | (pixels[o + 1] & 0xFF) << 16 | (pixels[o + 2] & 0xFF) << 8 | (pixels[o + 3] & 0xFF);
    }
}
