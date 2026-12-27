package com.openmason.engine.modeling.uv;

import com.openmason.engine.modeling.core.NativeModel;
import org.joml.Vector3f;

/** Lays a face out flat, along the axes its texture is projected along. */
public final class FaceProjectionUtil {

    private FaceProjectionUtil() {
    }

    /**
     * A face's outline stretched to 0 .. 1 with y down.
     *
     * @param positions   {@code x, y, z} per corner
     * @param vertexCount corners to use
     * @return every x, every y; or null when the face has no area
     */
    public static float[][] projectFaceToLocalSpace(float[] positions, int vertexCount) {
        if (positions == null || vertexCount < 3 || positions.length < vertexCount * 3) {
            return null;
        }
        float[] flat = NativeModel.flattenPolygon(positions, vertexCount);
        return flat == null ? null : split(flat);
    }

    /** A face's normal, from the largest triangle at its first corner. Not of unit length; zero when it has none. */
    public static Vector3f computeRobustFaceNormal(float[] positions, int vertexCount) {
        float[] n = NativeModel.polygonNormal(positions, vertexCount);
        return new Vector3f(n[0], n[1], n[2]);
    }

    /** Every x, then every y, as two arrays. */
    public static float[][] split(float[] flat) {
        int n = flat.length / 2;
        return new float[][] {java.util.Arrays.copyOf(flat, n), java.util.Arrays.copyOfRange(flat, n, 2 * n)};
    }
}
