package com.openmason.engine.modeling.parts;

import com.openmason.engine.modeling.analysis.WindingAnalyzer;
import com.openmason.engine.modeling.parts.PartMeshRebuilder.PartGeometry;
import com.openmason.engine.modeling.parts.PartShapeFactory.Shape;
import org.joml.Vector3f;
import org.junit.jupiter.api.Test;

import java.util.EnumSet;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertTrue;

/**
 * The primitives number their faces by the model standard (front = -Z, OMO 1.10): the cube's face 0 is the -Z
 * front, face 1 the +Z back, then -X, +X, +Y, -Y (engine-voxel StampFaceConventions); the pane, cross and
 * pyramid put their front toward -Z too. Faces wind CCW seen from outside.
 */
class ShapeFrontFaceTest {

    /** Outward unit normal of every face id, from the first triangle carrying it. */
    private static Vector3f[] faceNormals(Shape shape) {
        PartGeometry part = PartShapeFactory.createGeometry(shape, "p", new Vector3f(1, 1, 1));
        float[] v = part.vertices();
        int[] idx = part.indices();
        int[] triFace = part.triangleToFaceId();
        int faces = 0;
        for (int f : triFace) faces = Math.max(faces, f + 1);
        Vector3f[] out = new Vector3f[faces];
        for (int t = 0; t < triFace.length; t++) {
            if (out[triFace[t]] != null) continue;
            Vector3f a = corner(v, idx[t * 3]);
            Vector3f e1 = corner(v, idx[t * 3 + 1]).sub(a);
            Vector3f e2 = corner(v, idx[t * 3 + 2]).sub(a);
            out[triFace[t]] = e1.cross(e2).normalize();
        }
        return out;
    }

    private static Vector3f corner(float[] v, int i) {
        return new Vector3f(v[i * 3], v[i * 3 + 1], v[i * 3 + 2]);
    }

    private static void assertNormal(float x, float y, float z, Vector3f n, String what) {
        assertEquals(x, n.x, 1e-5f, what + " x");
        assertEquals(y, n.y, 1e-5f, what + " y");
        assertEquals(z, n.z, 1e-5f, what + " z");
    }

    @Test
    void cubeFaceZeroIsTheMinusZFront() {
        Vector3f[] n = faceNormals(Shape.CUBE);
        assertEquals(6, n.length);
        assertNormal(0, 0, -1, n[0], "face 0 (front)");
        assertNormal(0, 0, 1, n[1], "face 1 (back)");
        assertNormal(-1, 0, 0, n[2], "face 2 (left)");
        assertNormal(1, 0, 0, n[3], "face 3 (right)");
        assertNormal(0, 1, 0, n[4], "face 4 (top)");
        assertNormal(0, -1, 0, n[5], "face 5 (bottom)");
    }

    @Test
    void cubeFacesKeepTheirUvLayoutSeenFromOutside() {
        PartGeometry part = PartShapeFactory.createGeometry(Shape.CUBE, "p", new Vector3f(1, 1, 1));
        float[] uv = part.texCoords();
        float[] v = part.vertices();
        for (int face = 0; face < 6; face++) {
            int c = face * 4;
            // BL, BR, TR, TL = uv (0,1) (1,1) (1,0) (0,0); on the side faces v = 1 is the bottom edge.
            assertEquals(0f, uv[c * 2]);
            assertEquals(1f, uv[c * 2 + 1]);
            assertEquals(0f, uv[(c + 3) * 2 + 1]);
            if (face < 4) {
                assertTrue(v[c * 3 + 1] < v[(c + 3) * 3 + 1], "face " + face + ": v = 1 at the bottom");
            }
        }
        // The front seen from -Z (looking toward +Z): its bottom-left corner is on +X, the viewer's left.
        assertEquals(0.5f, v[0], 1e-6f);
        assertEquals(-0.5f, v[2], 1e-6f);
    }

    @Test
    void paneFaceZeroFacesMinusZ() {
        Vector3f[] n = faceNormals(Shape.PANE);
        assertNormal(0, 0, -1, n[0], "pane face 0");
        assertNormal(0, 0, 1, n[1], "pane face 1");
    }

    @Test
    void crossFrontsFaceTowardMinusZ() {
        Vector3f[] n = faceNormals(Shape.CROSS);
        for (int f = 0; f < 4; f++) {
            assertEquals(f % 2 == 0 ? -1f : 1f, Math.signum(n[f].z), "cross face " + f);
            assertEquals(0f, n[f].y, 1e-6f);
        }
        assertEquals(-n[0].x, n[1].x, 1e-6f, "face 1 is face 0's back");
        assertEquals(-n[2].x, n[3].x, 1e-6f, "face 3 is face 2's back");
    }

    @Test
    void spriteFacesMinusZAndIsTheOldQuadTurnedHalfATurn() {
        Vector3f[] n = faceNormals(Shape.SPRITE);
        assertNormal(0, 0, -1, n[0], "sprite face");
        PartGeometry part = PartShapeFactory.createGeometry(Shape.SPRITE, "p", new Vector3f(2, 3, 1));
        // The pre-2026-12-04 quad (facing +Z), frozen; the new one is it with x and z negated, same UVs.
        float[] old = {-1, -1.5f, 0, 1, -1.5f, 0, 1, 1.5f, 0, -1, 1.5f, 0};
        float[] v = part.vertices();
        for (int i = 0; i < old.length; i++) {
            assertEquals(i % 3 == 1 ? old[i] : -old[i], v[i], 0f, "corner float " + i);
        }
        org.junit.jupiter.api.Assertions.assertArrayEquals(new float[]{0, 1, 1, 1, 1, 0, 0, 0}, part.texCoords());
        // Seen from -Z the texture reads normally: its left edge (u = 0) is on +X, the viewer's left.
        assertEquals(1f, v[0], 0f);
    }

    @Test
    void pyramidSidesFollowTheCubeOrder() {
        Vector3f[] n = faceNormals(Shape.PYRAMID);
        assertEquals(5, n.length);
        assertTrue(n[0].z < 0 && Math.abs(n[0].x) < 1e-6f, "face 0 leans toward -Z");
        assertTrue(n[1].z > 0 && Math.abs(n[1].x) < 1e-6f, "face 1 leans toward +Z");
        assertTrue(n[2].x < 0 && Math.abs(n[2].z) < 1e-6f, "face 2 leans toward -X");
        assertTrue(n[3].x > 0 && Math.abs(n[3].z) < 1e-6f, "face 3 leans toward +X");
        assertNormal(0, -1, 0, n[4], "base");
    }

    @Test
    void everyFaceOfASolidLooksOutward() {
        for (Shape shape : EnumSet.complementOf(EnumSet.of(Shape.PANE, Shape.SPRITE, Shape.CROSS))) {
            PartGeometry g = PartShapeFactory.createGeometry(shape, "p", new Vector3f(2, 0.5f, 3));
            WindingAnalyzer.PartReport report = WindingAnalyzer.analyzeSoup("p", g.vertices(), g.indices(), g.triangleToFaceId());
            assertTrue(report.closed(), shape.name());
            assertEquals(report.faceCount(), report.outward(), shape.name());
        }
    }
}
