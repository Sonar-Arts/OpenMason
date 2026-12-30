package com.openmason.engine.rendering.postfx;

import org.joml.Matrix4f;
import org.joml.Matrix4fc;
import org.junit.jupiter.api.Test;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertTrue;

/** The binding of {@code mpo_projection}: every value of the lens arrives, both matrices come back. */
class ProjectionsTest {

    @Test
    void aLensMakesAProjectionWithAndWithoutTheJitter() {
        Matrix4f still = new Matrix4f(), jittered = new Matrix4f();
        assertEquals(60f, Projections.perspective(300, 200, 60f, 900f, 0.01f, -0.02f, still, jittered));
        Matrix4f wanted = new Matrix4f().setPerspective((float) Math.toRadians(60), 1.5f, 0.1f, 900f);
        assertEquals(wanted, still);
        assertEquals(wanted.translateLocal(0.01f, -0.02f, 0f), jittered);
        // What JOML's shorter paths go by.
        assertTrue((still.properties() & Matrix4fc.PROPERTY_PERSPECTIVE) != 0);
        assertEquals(0, jittered.properties() & Matrix4fc.PROPERTY_PERSPECTIVE);
        assertEquals(120f, Projections.perspective(300, 200, 170f, 900f, 0f, 0f, still, jittered));
        assertEquals(still, jittered);
    }
}
