package com.openmason.main.systems.rendering.model.editing.subrenders.edge;

import com.openmason.engine.rendering.debug.DebugDraw;
import com.openmason.engine.rendering.debug.DebugStyle;
import org.joml.Matrix4f;
import org.joml.Vector3f;

/**
 * The knife tool's preview: a line from the first cut point to the hovered position and a mark on each, seen through
 * the model, among the viewport's debug shapes.
 *
 * <p>Color: orange (1.0, 0.6, 0.0) to match edge hover highlighting.
 */
public class KnifePreviewRenderer {

    private static final DebugStyle LINE = DebugStyle.of(1.0f, 0.6f, 0.0f, 1.0f).width(2.0f).seenThrough();
    private static final DebugStyle MARK = LINE.width(8.0f);

    private boolean active = false;

    // Preview line endpoints (model space)
    private Vector3f startPoint = null;
    private Vector3f endPoint = null;
    private boolean hasPreviewLine = false;

    // Cut point indicator (committed first cut)
    private Vector3f cutPoint = null;
    private boolean hasCutPoint = false;

    // Hover point indicator (where the next cut will land)
    private Vector3f hoverPoint = null;
    private boolean hasHoverPoint = false;

    /**
     * Set the preview line from first cut point to the current hover position.
     *
     * @param start First cut point in model space
     * @param end Current hover position in model space
     */
    public void setPreviewLine(Vector3f start, Vector3f end) {
        this.startPoint = start;
        this.endPoint = end;
        this.hasPreviewLine = (start != null && end != null);
    }

    /**
     * Set the cut point indicator (shown after first click).
     *
     * @param point Cut point position in model space, or null to clear
     */
    public void setCutPoint(Vector3f point) {
        this.cutPoint = point;
        this.hasCutPoint = (point != null);
    }

    /**
     * Set the hover point indicator (shows where the next cut will land on the hovered edge).
     *
     * @param point Hover position in model space, or null to clear
     */
    public void setHoverPoint(Vector3f point) {
        this.hoverPoint = point;
        this.hasHoverPoint = (point != null);
    }

    /**
     * Clear all preview state.
     */
    public void clearPreview() {
        this.startPoint = null;
        this.endPoint = null;
        this.cutPoint = null;
        this.hoverPoint = null;
        this.hasPreviewLine = false;
        this.hasCutPoint = false;
        this.hasHoverPoint = false;
    }

    /**
     * Set whether the knife preview is active.
     */
    public void setActive(boolean active) {
        this.active = active;
        if (!active) {
            clearPreview();
        }
    }

    /**
     * @return true if the preview renderer is active and has something to draw
     */
    public boolean isActive() {
        return active && (hasPreviewLine || hasCutPoint || hasHoverPoint);
    }

    /**
     * Adds the preview to this frame's shapes.
     *
     * @param modelMatrix Model transformation matrix
     */
    public void draw(DebugDraw debug, Matrix4f modelMatrix) {
        if (!active) {
            return;
        }
        if (hasPreviewLine) {
            Vector3f a = modelMatrix.transformPosition(startPoint, new Vector3f());
            Vector3f b = modelMatrix.transformPosition(endPoint, new Vector3f());
            debug.line(a.x, a.y, a.z, b.x, b.y, b.z, LINE);
        }
        if (hasCutPoint) {
            mark(debug, modelMatrix, cutPoint);
        }
        if (hasHoverPoint) {
            mark(debug, modelMatrix, hoverPoint);
        }
    }

    private static void mark(DebugDraw debug, Matrix4f modelMatrix, Vector3f point) {
        Vector3f p = modelMatrix.transformPosition(point, new Vector3f());
        debug.point(p.x, p.y, p.z, MARK);
    }
}
