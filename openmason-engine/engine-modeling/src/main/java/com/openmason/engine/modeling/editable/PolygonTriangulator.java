package com.openmason.engine.modeling.editable;

import org.joml.Vector3f;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

/**
 * Triangulates a polygon loop, correctly handling concave polygons and loops
 * with collinear vertices (e.g. {@code [A, midpoint, B, ...]} after edge
 * subdivision).
 *
 * <p>Thin binding over the native mesh pipeline ({@code co_polygon_triangulate}, {@link CendaMesh}; OpenMason #175
 * F3), bit for bit the Java this replaced: the loop normalized to its extent → Newell normal → projection onto the
 * best-fit plane → convex fast path (fan) → ear clipping. Always emits exactly {@code loop.length - 2} triangles; on
 * degenerate input it falls back to a fan with a warning rather than failing.
 */
public final class PolygonTriangulator {

    private static final Logger logger = LoggerFactory.getLogger(PolygonTriangulator.class);

    private PolygonTriangulator() {
        // Static utility — no instantiation
    }

    /**
     * Triangulate the polygon formed by {@code loop} (ordered boundary positions).
     *
     * @param loop Polygon boundary positions in winding order (≥ 3)
     * @return Loop-local index triples, {@code 3 * (loop.length - 2)} entries,
     *         wound consistently with the input loop
     */
    public static int[] triangulate(Vector3f[] loop) {
        int n = loop.length;
        if (n < 3) {
            throw new IllegalArgumentException("Polygon needs >= 3 vertices: " + n);
        }
        if (n == 3) {
            return new int[]{0, 1, 2};
        }
        CendaMesh.Triangulation t = CendaMesh.triangulate(coordinates(loop));
        logFallback(t.flags(), n, -1);
        return t.indices();
    }

    /** Logs a fan fallback of the native triangulator the way the Java triangulator did. */
    static void logFallback(int flags, int n, int faceId) {
        if (flags == 0) {
            return;
        }
        String face = faceId >= 0 ? "face " + faceId + ": " : "";
        if ((flags & CendaMesh.FACE_TRI_DEGENERATE_NORMAL) != 0) {
            logger.warn("{}Degenerate polygon normal ({} vertices) — falling back to fan triangulation", face, n);
        } else if ((flags & CendaMesh.FACE_TRI_ZERO_AREA) != 0) {
            logger.warn("{}Zero-area polygon ({} vertices) — falling back to fan triangulation", face, n);
        } else if ((flags & CendaMesh.FACE_TRI_NO_EAR) != 0) {
            logger.warn("{}Ear clipping found no ear ({} vertices) — finishing with fan", face, n);
        }
    }

    /**
     * Newell normal of a polygon loop — robust for non-planar and collinear
     * inputs, unlike a single cross product of the first three vertices.
     * Points out of a counter-clockwise loop. Not normalized.
     */
    public static Vector3f newellNormal(Vector3f[] loop) {
        float[] n = CendaMesh.triangulate(coordinates(loop)).newell();
        return new Vector3f(n[0], n[1], n[2]);
    }

    private static float[] coordinates(Vector3f[] loop) {
        float[] xyz = new float[loop.length * 3];
        for (int i = 0; i < loop.length; i++) {
            xyz[i * 3] = loop[i].x;
            xyz[i * 3 + 1] = loop[i].y;
            xyz[i * 3 + 2] = loop[i].z;
        }
        return xyz;
    }
}
