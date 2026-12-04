package com.openmason.engine.model;

import com.openmason.engine.nav.CendaNav;
import com.openmason.engine.nav.Steer;
import org.joml.Matrix4f;
import org.joml.Vector3f;
import org.junit.jupiter.api.Test;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assumptions.assumeTrue;

/** The one model-facing standard: front -Z, right +X, up +Y, yaw = JOML rotateY. */
class ModelFacingTest {

    private static final float[][] DIRECTIONS = {
        {0, -1}, {0, 1}, {1, 0}, {-1, 0}, {1, 1}, {-1, 1}, {1, -1}, {-1, -1},
        {0.3f, -0.8f}, {-2.5f, 0.1f}, {7f, 3f}, {-0.001f, -5f},
    };

    @Test
    void forward_is_the_minus_z_front_turned_by_joml_rotate_y() {
        for (float yaw = -720f; yaw <= 720f; yaw += 7.5f) {
            Vector3f viaMatrix = new Matrix4f().rotateY((float) Math.toRadians(yaw))
                .transformDirection(new Vector3f(0, 0, -1));
            Vector3f f = ModelFacing.forward(yaw, new Vector3f());
            assertEquals(viaMatrix.x, f.x, 1e-5f, "x at yaw " + yaw);
            assertEquals(0.0f, f.y);
            assertEquals(viaMatrix.z, f.z, 1e-5f, "z at yaw " + yaw);
        }
        // The fixed points of the standard.
        assertVec(0, -1, ModelFacing.forward(0, new Vector3f()));    // yaw 0: front stays -Z
        assertVec(0, 1, ModelFacing.forward(180, new Vector3f()));   // yaw 180: faces +Z
        assertVec(-1, 0, ModelFacing.forward(90, new Vector3f()));
        assertVec(1, 0, ModelFacing.forward(270, new Vector3f()));
    }

    @Test
    void yaw_toward_matches_the_old_offset_180_rule() {
        assertEquals(180.0f, ModelFacing.yawToward(0, 1), 1e-4f);
        assertEquals(270.0f, ModelFacing.yawToward(1, 0), 1e-4f);
        assertEquals(90.0f, ModelFacing.yawToward(-1, 0), 1e-4f);
        assertEquals(360.0f, ModelFacing.yawToward(0, -1), 1e-4f); // not wrapped
        for (float[] d : DIRECTIONS) {
            float old = (float) Math.toDegrees(Math.atan2(d[0], d[1])) + 180.0f;
            assertEquals(old, ModelFacing.yawToward(d[0], d[1]));
            assertEquals(ModelFacing.yawToward(d[0], d[1]), ModelFacing.yawOfForward(d[0], d[1]));
        }
    }

    @Test
    void yaw_round_trips_through_forward() {
        for (float yaw = -540f; yaw <= 540f; yaw += 11.25f) {
            Vector3f f = ModelFacing.forward(yaw, new Vector3f());
            float back = ModelFacing.yawOfForward(f.x, f.z);
            assertEquals(0.0f, wrap(back - yaw), 1e-3f, "yaw " + yaw + " came back as " + back);
        }
    }

    @Test
    void forward_of_yaw_toward_points_along_the_direction() {
        for (float[] d : DIRECTIONS) {
            Vector3f f = ModelFacing.forward(ModelFacing.yawToward(d[0], d[1]), new Vector3f());
            Vector3f want = new Vector3f(d[0], 0, d[1]).normalize();
            assertEquals(1.0f, f.dot(want), 1e-5f, "parallel and same way for (" + d[0] + ", " + d[1] + ")");
        }
    }

    @Test
    void native_steering_uses_the_same_rule() {
        assumeTrue(CendaNav.isAvailable(), () -> "Cenda navigation: " + CendaNav.unavailableReason());
        for (float[] d : DIRECTIONS) {
            assertEquals(ModelFacing.yawToward(d[0], d[1]), Steer.yawFor(d[0], d[1]), 1e-4f,
                "(" + d[0] + ", " + d[1] + ")");
        }
    }

    private static void assertVec(float x, float z, Vector3f v) {
        assertEquals(x, v.x, 1e-6f);
        assertEquals(0.0f, v.y);
        assertEquals(z, v.z, 1e-6f);
    }

    private static float wrap(float deg) {
        float r = deg % 360.0f;
        if (r > 180.0f) r -= 360.0f;
        if (r < -180.0f) r += 360.0f;
        return r;
    }
}
