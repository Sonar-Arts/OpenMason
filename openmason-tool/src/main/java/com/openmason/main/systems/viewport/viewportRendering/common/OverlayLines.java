package com.openmason.main.systems.viewport.viewportRendering.common;

import com.openmason.engine.rendering.debug.DebugDraw;
import com.openmason.engine.rendering.debug.DebugStyle;
import org.joml.Matrix4f;
import org.joml.Vector3d;

import java.util.ArrayList;
import java.util.List;

/**
 * The lines and points a tab preview shows over its model (skeleton, sockets, targets), as debug shapes. They stay until
 * {@link #clear}; whether the model hides them is said when they are drawn. GL thread only.
 */
public final class OverlayLines implements AutoCloseable {

    private static final Vector3d MODEL_SPACE = new Vector3d();

    private record Line(double[] ends, float[] color) {
    }

    private record Point(float x, float y, float z, float[] color, float size) {
    }

    private final List<Line> lines = new ArrayList<>();
    private final List<Point> points = new ArrayList<>();
    private DebugDraw debug;

    public void clear() {
        lines.clear();
        points.clear();
    }

    /** @param rgba 0 .. 1 */
    public void line(float ax, float ay, float az, float bx, float by, float bz, float[] rgba) {
        lines.add(new Line(new double[] {ax, ay, az, bx, by, bz}, rgba));
    }

    /** @param size in pixels */
    public void point(float x, float y, float z, float[] rgba, float size) {
        points.add(new Point(x, y, z, rgba, size));
    }

    /** The points over the lines; {@code xray}: the model does not hide them. */
    public void draw(Matrix4f view, Matrix4f projection, boolean xray) {
        if (debug == null) debug = new DebugDraw();
        for (Line l : lines) debug.lines(l.ends, style(l.color, 1f, xray));
        for (Point p : points) debug.point(p.x, p.y, p.z, style(p.color, p.size, xray));
        debug.draw(view, projection, MODEL_SPACE, null);
        debug.advance(0f);
    }

    private static DebugStyle style(float[] c, float width, boolean xray) {
        return new DebugStyle(c[0], c[1], c[2], c[3], width, 0f, xray);
    }

    @Override
    public void close() {
        if (debug != null) debug.close();
        debug = null;
    }
}
