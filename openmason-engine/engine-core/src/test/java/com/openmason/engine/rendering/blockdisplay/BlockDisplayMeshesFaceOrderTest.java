package com.openmason.engine.rendering.blockdisplay;

import org.joml.Vector3f;
import org.junit.jupiter.api.Test;

import static org.junit.jupiter.api.Assertions.assertEquals;

/**
 * The display cube's face order is the model standard's cube face-id order (front = -Z, OMO 1.10):
 * front(-Z), back(+Z), left(-X), right(+X), top(+Y), bottom(-Y); every face is wound CCW seen from outside,
 * and the MMS-face overload maps each display face to the MMS side it covers. GL-free.
 */
class BlockDisplayMeshesFaceOrderTest {

    /** Outward normal of each display face, in display order. */
    private static final float[][] NORMALS = {
            {0, 0, -1}, {0, 0, 1}, {-1, 0, 0}, {1, 0, 0}, {0, 1, 0}, {0, -1, 0}};
    /** The MMS face (0 top, 1 bottom, 2 north -Z, 3 south +Z, 4 east +X, 5 west -X) of each display face. */
    private static final int[] MMS = {2, 3, 5, 4, 0, 1};

    @Test
    void faceZeroIsTheMinusZFrontAndEveryFaceWindsOutward() {
        for (int f = 0; f < 6; f++) {
            float[] c = BlockDisplayMeshes.displayFaceCorners(f);
            Vector3f a = new Vector3f(c[0], c[1], c[2]);
            Vector3f e1 = new Vector3f(c[3], c[4], c[5]).sub(a);
            Vector3f e2 = new Vector3f(c[6], c[7], c[8]).sub(a);
            Vector3f n = e1.cross(e2).normalize();
            assertEquals(NORMALS[f][0], n.x, 1e-6f, "face " + f + " normal x");
            assertEquals(NORMALS[f][1], n.y, 1e-6f, "face " + f + " normal y");
            assertEquals(NORMALS[f][2], n.z, 1e-6f, "face " + f + " normal z");
            for (int k = 0; k < 4; k++) {
                float onPlane = c[k * 3] * NORMALS[f][0] + c[k * 3 + 1] * NORMALS[f][1] + c[k * 3 + 2] * NORMALS[f][2];
                assertEquals(0.5f, onPlane, 1e-6f, "face " + f + " corner " + k + " lies on its side");
            }
        }
    }

    @Test
    void theMmsOverloadAsksEachSideByItsMmsFace() {
        for (int f = 0; f < 6; f++) {
            assertEquals(MMS[f], BlockDisplayMeshes.mmsFaceOfDisplayFace(f), "display face " + f);
        }
    }
}
