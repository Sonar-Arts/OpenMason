package com.openmason.main.systems.rendering.model.editing.subrenders.face.operations;

import com.openmason.main.systems.rendering.model.editing.picking.ModelPicking;
import com.openmason.main.systems.viewport.input.InputContext;
import com.openmason.main.systems.viewport.state.EditModeManager;
import com.openmason.main.systems.viewport.state.FaceSelectionState;
import com.openmason.main.systems.rendering.model.editing.subrenders.face.FaceRenderer;
import com.openmason.main.systems.rendering.model.editing.subrenders.vertex.VertexRenderer;
import com.openmason.main.systems.menus.textureCreator.keyboard.KeyCodeTranslator;
import org.joml.Matrix4f;
import org.joml.Vector3f;
import org.lwjgl.glfw.GLFW;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

/**
 * Handles all face selection and manipulation input for the viewport.
 *
 * Responsibilities:
 * - Update face hover detection via raycasting
 * - Handle face selection (click to select, but ONLY if no vertex is hovered)
 * - Handle ESC key (clear selection)
 *
 * Design:
 * - Single Responsibility: Face interaction only
 * - Delegation: FaceRenderer for hover
 * - Priority: LOWEST (blocks only gizmo and camera, lower than vertex)
 * - CRITICAL: Checks vertex hover before selecting face (faces have lowest priority)
 * - Returns true if input was handled (face selected, etc.)
 */
public class FaceInputController {

    private static final Logger logger = LoggerFactory.getLogger(FaceInputController.class);

    private FaceRenderer faceRenderer = null;
    private FaceSelectionState faceSelectionState = null;
    private com.openmason.engine.rendering.viewer.transform.TransformState transformState = null;
    private VertexRenderer vertexRenderer = null; // For priority check!

    /**
     * Set the face renderer for hover detection.
     */
    public void setFaceRenderer(FaceRenderer faceRenderer) {
        this.faceRenderer = faceRenderer;
        logger.debug("Face renderer set in FaceInputController");
    }

    /**
     * Set the face selection state for selection management.
     */
    public void setFaceSelectionState(FaceSelectionState faceSelectionState) {
        this.faceSelectionState = faceSelectionState;
        logger.debug("Face selection state set in FaceInputController");
    }

    /**
     * Set the transform state for model matrix access.
     */
    public void setTransformState(com.openmason.engine.rendering.viewer.transform.TransformState transformState) {
        this.transformState = transformState;
        logger.debug("Transform state set in FaceInputController");
    }

    /**
     * Set the vertex renderer for priority checking.
     * CRITICAL: Face controller needs to check if a vertex is hovered before selecting a face.
     */
    public void setVertexRenderer(VertexRenderer vertexRenderer) {
        this.vertexRenderer = vertexRenderer;
        logger.debug("Vertex renderer set in FaceInputController for priority checking");
    }

    /**
     * Handle face input.
     *
     * Priority: LOWEST (lower than vertex, higher than gizmo and camera)
     * - Vertex controller processes first (highest priority)
     * - Face only selects if no vertex is hovered
     *
     * @param context Input context with mouse state
     * @return True if face input was handled (blocks gizmo and camera)
     */
    public boolean handleInput(InputContext context) {
        if (faceRenderer == null || !faceRenderer.isInitialized() || !faceRenderer.isEnabled() ||
            faceSelectionState == null) {
            return false; // Face system not available
        }

        // Update face hover detection
        updateFaceHover(context);
        // A click on a GPU readback that is still a frame behind reads it now (#175 F4): the click selects what
        // is under the cursor, never the previous hover
        if (context.mouseClicked && context.mouseInBounds && ModelPicking.resolveForClick()) {
            updateFaceHover(context);
        }

        // Handle ESC key to deselect face
        if (KeyCodeTranslator.isKeyPressed(GLFW.GLFW_KEY_ESCAPE)) {
            if (faceSelectionState.hasSelection()) {
                // Clear selection
                faceSelectionState.clearSelection();
                faceRenderer.clearSelection();
                logger.debug("Face selection cleared (ESC key pressed)");
                return true;
            }
        }

        // Handle mouse click for face selection
        // CRITICAL: Only select face if NOT hovering over a vertex (faces have lowest priority)
        if (context.mouseInBounds && context.mouseClicked) {
            int hoveredVertex = (vertexRenderer != null) ? vertexRenderer.getHoveredVertexIndex() : -1;
            int hoveredFace = faceRenderer.getHoveredFaceIndex();

            // PRIORITY: Only select face if no vertex is hovered
            if (hoveredVertex < 0 && hoveredFace >= 0) {
                // Clicking on a hovered face (and no vertex)
                // Get vertices and indices from topology-backed triangle data
                Vector3f[] faceVertices = faceRenderer.getTriangleVertexPositionsForFace(hoveredFace);
                int[] vertexIndices = faceRenderer.getTriangleVertexIndicesForFace(hoveredFace);

                if (faceVertices != null && faceVertices.length >= 3 &&
                    vertexIndices != null && vertexIndices.length >= 3) {

                    if (faceSelectionState.isSelected(hoveredFace)) {
                        // Click on selected → unselect it
                        faceSelectionState.toggleFace(hoveredFace, faceVertices, vertexIndices);
                        faceRenderer.updateSelectionSet(faceSelectionState.getSelectedFaceIndices());
                        logger.debug("Face {} unselected (now {} selected)",
                                hoveredFace, faceSelectionState.getSelectionCount());
                    } else {
                        // Click on unselected → add to selection (multi-select)
                        faceSelectionState.toggleFace(hoveredFace, faceVertices, vertexIndices);
                        faceRenderer.updateSelectionSet(faceSelectionState.getSelectedFaceIndices());
                        logger.debug("Face {} added to selection (now {} selected)",
                                hoveredFace, faceSelectionState.getSelectionCount());
                    }

                    return true; // Block lower-priority controllers
                }
            }
            // Clicking on empty space → do nothing (use ESC to clear selection)
        }

        return false; // No face input handled
    }

    /**
     * Update face hover detection.
     * PRIORITY: Only update face hover if no vertex is hovered.
     * Vertices have highest priority, faces have lowest.
     * Only processes hover when EditMode is FACE.
     */
    private void updateFaceHover(InputContext context) {
        if (faceRenderer == null || !faceRenderer.isInitialized() || !faceRenderer.isEnabled()) {
            return;
        }

        // Skip hover detection if not in FACE edit mode
        if (!EditModeManager.getInstance().isFaceEditingAllowed()) {
            faceRenderer.clearHover();
            return;
        }

        // PRIORITY CHECK: Only update face hover if vertex is NOT hovered
        int hoveredVertex = (vertexRenderer != null) ? vertexRenderer.getHoveredVertexIndex() : -1;
        if (hoveredVertex >= 0) {
            // Vertex is hovered - clear face hover (vertex has highest priority)
            faceRenderer.clearHover();
            return;
        }

        // Get model matrix for proper face transformation
        Matrix4f modelMatrix = (transformState != null)
                ? transformState.getTransformMatrix()
                : new Matrix4f(); // Identity if no transform state

        // Update face hover with camera matrices AND model matrix for raycasting
        faceRenderer.handleMouseMove(
                context.mouseX,
                context.mouseY,
                context.viewMatrix,
                context.projectionMatrix,
                modelMatrix,
                context.viewportWidth,
                context.viewportHeight
        );
    }

}
