package com.openmason.engine.rendering.debug;

import org.joml.Matrix4f;
import org.joml.Vector3d;
import org.joml.Vector3f;
import org.junit.jupiter.api.Test;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertThrows;

/** The {@link DebugDraw} binding without GL; the shapes themselves are the native {@code debug_draw} test's. */
class DebugDrawTest {

    private static final DebugStyle STYLE = DebugStyle.of(1, 1, 0, 1);

    @Test
    void everyShapeArrives() {
        try (DebugDraw debug = new DebugDraw()) {
            int lines = 0;
            debug.line(0, 0, 0, 1, 1, 1, STYLE);
            assertEquals(lines += 1, debug.lineCount());
            debug.lines(new double[12], STYLE);
            assertEquals(lines += 2, debug.lineCount());
            debug.path(new double[9], false, STYLE);
            assertEquals(lines += 2, debug.lineCount());
            debug.path(new double[9], true, STYLE);
            assertEquals(lines += 3, debug.lineCount());
            debug.path(new double[3], false, STYLE);
            debug.point(0, 0, 0, STYLE);
            assertEquals(lines += 1, debug.lineCount());
            debug.box(0, 0, 0, 1, 1, 1, STYLE);
            assertEquals(lines += 12, debug.lineCount());
            debug.circle(0, 0, 0, new Vector3f(0, 1, 0), 2, STYLE);
            assertEquals(lines += 32, debug.lineCount());
            debug.sphere(0, 0, 0, 2, STYLE);
            assertEquals(lines += 96, debug.lineCount());
            debug.frustum(new Matrix4f().perspective(1, 1, 1, 100), new Vector3d(), STYLE);
            assertEquals(lines += 12, debug.lineCount());
            debug.path(new double[3 * 1000], false, STYLE.lasting(Float.POSITIVE_INFINITY)); // more than its first room
            assertEquals(lines + 999, debug.lineCount());
            debug.clear();
            assertEquals(0, debug.lineCount());
        }
    }

    @Test
    void badShapesAreRefused() {
        DebugDraw debug = new DebugDraw();
        assertThrows(IllegalArgumentException.class, () -> debug.sphere(0, 0, 0, 1, STYLE.width(0)));
        assertThrows(IllegalArgumentException.class, () -> debug.circle(0, 0, 0, new Vector3f(), 1, STYLE));
        assertThrows(IllegalArgumentException.class, () -> debug.advance(-1));
        assertEquals(0, debug.lineCount());
        debug.close();
        debug.close();
        assertThrows(IllegalStateException.class, () -> debug.point(0, 0, 0, STYLE));
    }
}
