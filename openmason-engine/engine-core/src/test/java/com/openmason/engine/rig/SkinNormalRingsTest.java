package com.openmason.engine.rig;

import org.junit.jupiter.api.BeforeAll;
import org.junit.jupiter.api.Test;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertFalse;
import static org.junit.jupiter.api.Assertions.assertThrows;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;

/**
 * The FFM binding of {@code cr_skin_normal_rings} (OpenMason #180): empty rings on a patch that moves with one blended
 * matrix and on an unskinned mesh, rings where the joints change, neighbours as vertex indices, triangle pairs as local
 * indices whose summed cross products give the surface normal, and the errors the C side reports.
 */
class SkinNormalRingsTest {

    @BeforeAll
    static void needsNative() {
        assumeTrue(CendaRig.isAvailable(), () -> "native rig: " + CendaRig.unavailableReason());
    }

    /** A 3x3 grid in the XY plane, counter-clockwise from +Z. */
    private static float[] gridPositions() {
        float[] p = new float[27];
        for (int y = 0; y < 3; y++) {
            for (int x = 0; x < 3; x++) {
                int v = y * 3 + x;
                p[v * 3] = x;
                p[v * 3 + 1] = y;
            }
        }
        return p;
    }

    private static int[] gridIndices() {
        int[] idx = new int[24];
        int i = 0;
        for (int y = 0; y < 2; y++) {
            for (int x = 0; x < 2; x++) {
                int a = y * 3 + x, b = a + 1, c = a + 3, d = c + 1;
                idx[i++] = a; idx[i++] = b; idx[i++] = d;
                idx[i++] = a; idx[i++] = d; idx[i++] = c;
            }
        }
        return idx;
    }

    @Test
    void uniformPatchesAndUnskinnedMeshesHaveNoRings() {
        int[] joints = new int[9];
        SkinNormalRings uniform = SkinNormalRings.build(gridPositions(), gridIndices(), PackedSkin.rigid(joints));
        assertFalse(uniform.any());
        assertEquals(9, uniform.vertexCount());
        SkinNormalRings unskinned = SkinNormalRings.build(gridPositions(), gridIndices(), null);
        assertFalse(unskinned.any());
    }

    @Test
    void aJointChangeGivesRingsAlongTheSurface() {
        int[] joints = new int[9];
        joints[2] = joints[5] = joints[8] = 1;
        float[] p = gridPositions();
        SkinNormalRings rings = SkinNormalRings.build(p, gridIndices(), PackedSkin.rigid(joints));
        assertTrue(rings.any());
        int off = rings.ranges()[4 * 2], packed = rings.ranges()[4 * 2 + 1];
        int neighbours = packed & 0xff, triangles = packed >>> 8;
        assertEquals(6, neighbours);
        assertEquals(6, triangles);
        double nz = 0;
        for (int t = 0; t < triangles; t++) {
            int pair = rings.data()[off + neighbours + t];
            int a = rings.data()[off + (pair & 0xffff)], b = rings.data()[off + (pair >>> 16)];
            double ax = p[a * 3] - p[12], ay = p[a * 3 + 1] - p[13];
            double bx = p[b * 3] - p[12], by = p[b * 3 + 1] - p[13];
            nz += ax * by - ay * bx;
        }
        assertTrue(nz > 0, "the ring's normal is the triangles' winding normal (+Z)");
        assertEquals(0, rings.ranges()[0 * 2 + 1], "the left corner sees only joint 0: no ring");
    }

    @Test
    void badInputIsRejected() {
        int[] idx = gridIndices();
        idx[3] = 99;
        assertThrows(IllegalArgumentException.class,
                () -> SkinNormalRings.build(gridPositions(), idx, PackedSkin.rigid(new int[9])));
        assertThrows(IllegalArgumentException.class,
                () -> SkinNormalRings.build(gridPositions(), gridIndices(), PackedSkin.rigid(new int[4])));
    }
}
