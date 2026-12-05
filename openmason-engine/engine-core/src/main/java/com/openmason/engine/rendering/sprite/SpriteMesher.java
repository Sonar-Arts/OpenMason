package com.openmason.engine.rendering.sprite;

import com.openmason.engine.format.omo.CendaSpriteMesh;

import java.awt.image.BufferedImage;

/**
 * Turns a sprite into a closed, textured, extruded mesh (the item model that replaces {@link SpriteVoxels}' one cube
 * per pixel): greedy-merged front / back faces, side walls along every transparent edge, UVs that sample the sprite
 * itself. The meshing is native ({@code co_sprite_mesh_*}, rules in {@code cenda/sprite_mesh.h}); this class only
 * maps the {@link SpriteVoxels} layout onto the native parameters. No Java fallback.
 *
 * <p>The sprite faces -Z, Open Mason's model standard (2026-12-04): its FRONT quads face -Z and the picture reads
 * normally seen from -Z (its right edge at -X). For any {@link Params} the mesh is exactly the pre-2026-12-04 (+Z
 * front) mesh turned half a turn about +Y: x -> -x and z -> -z on positions and normals, every other array the same.
 */
public final class SpriteMesher {

    private SpriteMesher() {
    }

    /**
     * How a sprite is laid out (front -Z). Pixel {@code (x, y)} of a {@code w x h} sprite (image rows top-down) covers
     * the cell centred at {@code ((w p)/2 - x p - offsetX, -(h p)/2 + (h-1-y) p + offsetY)} with edge {@code p}, the
     * {@link SpriteVoxels} voxel layout; the mesh spans Z in {@code -centerZ +- depth/2}. Pixels with alpha below
     * {@code alphaThreshold} are transparent. (The +Z-front layout of before 2026-12-04 turned half a turn about +Y:
     * offsetX and centerZ keep their numbers and now shift along the picture's right (-X) and front (-Z).)
     *
     * @param pixelSize      edge of one texel cell in model units (> 0)
     * @param depth          thickness (> 0)
     * @param offsetX        shift of the whole sprite toward the picture's right (-X)
     * @param offsetY        Y shift of the whole sprite (SpriteVoxels raises sprites by 0.3)
     * @param centerZ        shift of the mid plane toward the front (-Z): the mid plane is at {@code -centerZ}
     * @param alphaThreshold opaque = alpha >= this (0 .. 256)
     * @param merge          greedy-merge faces and wall runs (false = one quad per pixel face, no T-junctions)
     */
    public record Params(float pixelSize, float depth, float offsetX, float offsetY, float centerZ,
                         int alphaThreshold, boolean merge) {

        /** Exactly {@link SpriteVoxels}' layout: 0.02 cells, one cell thick, raised by 0.3, threshold 10, merged. */
        public static Params voxelCompatible() {
            return new Params(SpriteVoxels.SPRITE_SCALE, SpriteVoxels.VOXEL_SIZE, 0f, SpriteVoxels.VERTICAL_OFFSET,
                0f, SpriteVoxels.ALPHA_THRESHOLD, true);
        }

        public Params withPixelSize(float size) {
            return new Params(size, depth, offsetX, offsetY, centerZ, alphaThreshold, merge);
        }

        public Params withDepth(float d) {
            return new Params(pixelSize, d, offsetX, offsetY, centerZ, alphaThreshold, merge);
        }

        public Params withAlphaThreshold(int threshold) {
            return new Params(pixelSize, depth, offsetX, offsetY, centerZ, threshold, merge);
        }

        public Params withMerge(boolean m) {
            return new Params(pixelSize, depth, offsetX, offsetY, centerZ, alphaThreshold, m);
        }

        /**
         * X of the image's left edge (seen from the -Z front; columns run toward -X) for a sprite {@code width} texels
         * wide: the native {@code origin_x}.
         */
        public float originX(int width) {
            return (width * pixelSize) / 2.0f + pixelSize / 2.0f - offsetX;
        }

        /** Y of the image's bottom edge for a sprite {@code height} texels tall. */
        public float originY(int height) {
            return -(height * pixelSize) / 2.0f - pixelSize / 2.0f + offsetY;
        }
    }

    /** True when the native sprite mesher is usable. */
    public static boolean isAvailable() {
        return CendaSpriteMesh.isAvailable();
    }

    /** Why the native sprite mesher is unavailable, or null when it is available. */
    public static String unavailableReason() {
        return CendaSpriteMesh.unavailableReason();
    }

    /**
     * The mesh of a {@code width x height} sprite.
     *
     * @param argb ARGB pixels (BufferedImage.getRGB layout), row-major, top row first
     * @throws IllegalArgumentException for malformed input (the native reason)
     * @throws IllegalStateException    when the native mesher is unavailable
     */
    public static SpriteMesh mesh(int[] argb, int width, int height, Params params) {
        return CendaSpriteMesh.build(argb, width, height, params.pixelSize(), params.pixelSize(), params.depth(),
            params.originX(width), params.originY(height), -params.centerZ(), params.alphaThreshold(),
            params.merge() ? 0 : CendaSpriteMesh.NO_MERGE);
    }

    /** The mesh of {@code sprite} (read as ARGB). */
    public static SpriteMesh mesh(BufferedImage sprite, Params params) {
        int w = sprite.getWidth();
        int h = sprite.getHeight();
        return mesh(sprite.getRGB(0, 0, w, h, null, 0, w), w, h, params);
    }
}
