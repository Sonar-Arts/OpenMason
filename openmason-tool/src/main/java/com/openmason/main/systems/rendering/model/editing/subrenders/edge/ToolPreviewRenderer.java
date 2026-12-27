package com.openmason.main.systems.rendering.model.editing.subrenders.edge;

import com.openmason.engine.rendering.debug.DebugDraw;
import com.openmason.engine.rendering.debug.DebugStyle;
import org.joml.Matrix4f;
import org.joml.Vector3f;

/**
 * Overlay line segments of the modal tools (inset/extrude preview), seen through the model, among the viewport's debug
 * shapes. Segments are model-space endpoint pairs.
 *
 * <p>Color: orange (1.0, 0.6, 0.0) to match the other modal tool overlays.
 */
public class ToolPreviewRenderer {

    private static final DebugStyle LINE = DebugStyle.of(1.0f, 0.6f, 0.0f, 1.0f).width(2.0f).seenThrough();

    private boolean active = false;

    // Model-space segments: [x1,y1,z1, x2,y2,z2, ...] (length divisible by 6)
    private float[] segments = new float[0];

    /**
     * Set the preview line segments.
     *
     * @param lineSegments Flat model-space endpoint array [x1,y1,z1, x2,y2,z2, ...];
     *                     length must be divisible by 6. Null or empty clears the preview.
     */
    public void setLines(float[] lineSegments) {
        if (lineSegments == null || lineSegments.length < 6) {
            clear();
            return;
        }
        int usable = lineSegments.length - (lineSegments.length % 6);
        this.segments = java.util.Arrays.copyOf(lineSegments, usable);
    }

    /**
     * Clear all preview segments.
     */
    public void clear() {
        this.segments = new float[0];
    }

    /**
     * Set whether the tool preview is active.
     */
    public void setActive(boolean active) {
        this.active = active;
        if (!active) {
            clear();
        }
    }

    /**
     * @return true if the preview renderer is active and has something to draw
     */
    public boolean isActive() {
        return active && segments.length >= 6;
    }

    /**
     * Adds the preview to this frame's shapes.
     *
     * @param modelMatrix Model transformation matrix
     */
    public void draw(DebugDraw debug, Matrix4f modelMatrix) {
        if (!isActive()) {
            return;
        }
        double[] ends = new double[segments.length];
        Vector3f p = new Vector3f();
        for (int i = 0; i < ends.length; i += 3) {
            modelMatrix.transformPosition(p.set(segments[i], segments[i + 1], segments[i + 2]));
            ends[i] = p.x;
            ends[i + 1] = p.y;
            ends[i + 2] = p.z;
        }
        debug.lines(ends, LINE);
    }
}
