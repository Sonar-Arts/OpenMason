package com.openmason.engine.rendering.sprite;

/**
 * An extruded sprite mesh built by the native sprite mesher ({@link SpriteMesher}; rules in
 * {@code cenda/sprite_mesh.h}). Immutable: arrays are copied in and every accessor returns a copy.
 *
 * <p>Quad {@code q} owns vertices {@code [4q, 4q+4)}, triangles {@code 2q} and {@code 2q+1} and face id {@code q}
 * (one face id = one simple polygon). Quads come FRONT (-Z: the model standard's front), BACK (+Z), then the walls
 * RIGHT (-X: the picture's right edge), LEFT (+X), TOP (+Y), BOTTOM (-Y). (Before 2026-12-04 FRONT faced +Z and RIGHT
 * +X; the direction values are unchanged.) UVs follow the OMO convention: {@code u = px / width}, {@code v = py / height}, v = 0 at the
 * top image row.
 *
 * @param width           sprite width in texels
 * @param height          sprite height in texels
 * @param opaquePixels    pixels at or above the alpha threshold
 * @param positions       xyz per vertex
 * @param uvs             uv per vertex
 * @param normals         the quad's unit normal on each of its vertices
 * @param indices         3 per triangle
 * @param triangleFaceIds face id (= quad index) per triangle
 * @param quadDirections  {@link #FRONT} .. {@link #BOTTOM} per quad
 * @param quadTexels      per quad the texel rectangle it samples: x0, y0, x1, y1 (half open, image coordinates)
 * @param boundsMin       min corner of every vertex (zeros when empty)
 * @param boundsMax       max corner of every vertex (zeros when empty)
 */
public record SpriteMesh(int width, int height, int opaquePixels, float[] positions, float[] uvs, float[] normals,
                         int[] indices, int[] triangleFaceIds, int[] quadDirections, int[] quadTexels,
                         float[] boundsMin, float[] boundsMax) {

    public static final int FRONT = 0;
    public static final int BACK = 1;
    public static final int RIGHT = 2;
    public static final int LEFT = 3;
    public static final int TOP = 4;
    public static final int BOTTOM = 5;

    public SpriteMesh {
        positions = positions.clone();
        uvs = uvs.clone();
        normals = normals.clone();
        indices = indices.clone();
        triangleFaceIds = triangleFaceIds.clone();
        quadDirections = quadDirections.clone();
        quadTexels = quadTexels.clone();
        boundsMin = boundsMin.clone();
        boundsMax = boundsMax.clone();
    }

    public int quadCount() {
        return quadDirections.length;
    }

    public int vertexCount() {
        return positions.length / 3;
    }

    public int triangleCount() {
        return indices.length / 3;
    }

    public boolean isEmpty() {
        return quadDirections.length == 0;
    }

    /** Quads facing {@code direction} ({@link #FRONT} .. {@link #BOTTOM}). */
    public int quadCount(int direction) {
        int n = 0;
        for (int d : quadDirections) {
            if (d == direction) n++;
        }
        return n;
    }

    /** Quad {@code q}'s UV bounds {@code u0, v0, u1, v1} (= its texel rectangle / the sprite size). */
    public float[] quadUvBounds(int q) {
        return new float[]{(float) quadTexels[4 * q] / width, (float) quadTexels[4 * q + 1] / height,
            (float) quadTexels[4 * q + 2] / width, (float) quadTexels[4 * q + 3] / height};
    }

    @Override
    public float[] positions() {
        return positions.clone();
    }

    @Override
    public float[] uvs() {
        return uvs.clone();
    }

    @Override
    public float[] normals() {
        return normals.clone();
    }

    @Override
    public int[] indices() {
        return indices.clone();
    }

    @Override
    public int[] triangleFaceIds() {
        return triangleFaceIds.clone();
    }

    @Override
    public int[] quadDirections() {
        return quadDirections.clone();
    }

    @Override
    public int[] quadTexels() {
        return quadTexels.clone();
    }

    @Override
    public float[] boundsMin() {
        return boundsMin.clone();
    }

    @Override
    public float[] boundsMax() {
        return boundsMax.clone();
    }
}
