package com.openmason.engine.voxel.stamp.render;

import org.junit.jupiter.api.Test;

import static org.junit.jupiter.api.Assertions.assertEquals;

/** The cube face-id convention follows the model standard (front = -Z, OMO 1.10): face 0 north, face 1 south. */
class StampFaceConventionsTest {

    @Test
    void faceZeroIsTheMinusZFrontAndFaceOneThePlusZBack() {
        assertEquals(0, StampFaceConventions.GMR_FRONT);
        assertEquals(1, StampFaceConventions.GMR_BACK);
        assertEquals(StampFaceConventions.GMR_FRONT, StampFaceConventions.atlasNameToGmr("north"));
        assertEquals(StampFaceConventions.GMR_BACK, StampFaceConventions.atlasNameToGmr("south"));
        assertEquals(StampFaceConventions.MMS_NORTH, StampFaceConventions.gmrToMms(0));
        assertEquals(StampFaceConventions.MMS_SOUTH, StampFaceConventions.gmrToMms(1));
        assertEquals(StampFaceConventions.mmsFaceForAxis(2, false), StampFaceConventions.gmrToMms(0), "face 0 = -Z");
        assertEquals(StampFaceConventions.mmsFaceForAxis(2, true), StampFaceConventions.gmrToMms(1), "face 1 = +Z");
    }

    @Test
    void theOtherFacesAreUnchanged() {
        assertEquals(2, StampFaceConventions.atlasNameToGmr("west"));
        assertEquals(3, StampFaceConventions.atlasNameToGmr("east"));
        assertEquals(4, StampFaceConventions.atlasNameToGmr("top"));
        assertEquals(5, StampFaceConventions.atlasNameToGmr("bottom"));
        assertEquals(-1, StampFaceConventions.atlasNameToGmr("up"));
        assertEquals(StampFaceConventions.MMS_WEST, StampFaceConventions.gmrToMms(2));
        assertEquals(StampFaceConventions.MMS_EAST, StampFaceConventions.gmrToMms(3));
        assertEquals(StampFaceConventions.MMS_TOP, StampFaceConventions.gmrToMms(4));
        assertEquals(StampFaceConventions.MMS_BOTTOM, StampFaceConventions.gmrToMms(5));
    }

    @Test
    void sideNamesRoundTripThroughBothNumberings() {
        for (int gmr = 0; gmr < StampFaceConventions.FACE_COUNT; gmr++) {
            String side = StampFaceConventions.mmsToAtlasName(StampFaceConventions.gmrToMms(gmr));
            assertEquals(gmr, StampFaceConventions.atlasNameToGmr(side), side);
            assertEquals(StampFaceConventions.gmrToMms(gmr), StampFaceConventions.atlasNameToMms(side), side);
        }
    }
}
