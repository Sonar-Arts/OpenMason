package com.openmason.main.systems.viewport.input;

import com.openmason.main.systems.rendering.model.editing.picking.ModelPicking;
import com.openmason.main.systems.viewport.state.VertexSelectionState;
import com.openmason.main.systems.rendering.model.editing.subrenders.vertex.VertexRenderer;
import com.openmason.main.systems.menus.textureCreator.keyboard.KeyCodeTranslator;
import org.joml.Matrix4f;
import org.joml.Vector3f;
import org.lwjgl.glfw.GLFW;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;


/**
 * Handles all vertex selection and manipulation input for the viewport.
 *
 * Responsibilities:
 * - Update vertex hover detection via raycasting
 * - Handle vertex selection (click to select)
 * - Handle ESC key (clear selection)
 *
 * Design:
 * - Single Responsibility: Vertex interaction only
 * - Delegation: VertexRenderer for hover
 * - Priority: Highest (most precise selection, blocks all other input)
 * - Returns true if input was handled (vertex selected, etc.)
 */
public class VertexInputController {

    private static final Logger logger = LoggerFactory.getLogger(VertexInputController.class);

    private VertexRenderer vertexRenderer = null;
    private VertexSelectionState vertexSelectionState = null;
    private com.openmason.engine.rendering.viewer.transform.TransformState transformState = null;

    /**
     * Set the vertex renderer for hover detection.
     */
    public void setVertexRenderer(VertexRenderer vertexRenderer) {
        this.vertexRenderer = vertexRenderer;
        logger.debug("Vertex renderer set in VertexInputController");
    }

    /**
     * Set the vertex selection state for selection management.
     */
    public void setVertexSelectionState(VertexSelectionState vertexSelectionState) {
        this.vertexSelectionState = vertexSelectionState;
        logger.debug("Vertex selection state set in VertexInputController");
    }

    /**
     * Set the transform state for model matrix access.
     */
    public void setTransformState(com.openmason.engine.rendering.viewer.transform.TransformState transformState) {
        this.transformState = transformState;
        logger.debug("Transform state set in VertexInputController");
    }

    /**
     * Handle vertex input.
     *
     * @param context Input context with mouse state
     * @return True if vertex input was handled (blocks lower-priority controllers)
     */
    public boolean handleInput(InputContext context) {
        if (vertexRenderer == null || !vertexRenderer.isInitialized() || !vertexRenderer.isEnabled() ||
            vertexSelectionState == null) {
            return false; // Vertex system not available
        }

        // Update vertex hover detection
        updateVertexHover(context);
        // A click on a GPU readback that is still a frame behind reads it now (#175 F4): the click selects what
        // is under the cursor, never the previous hover
        if (context.mouseClicked && context.mouseInBounds && ModelPicking.resolveForClick()) {
            updateVertexHover(context);
        }

        // Handle ESC key to deselect vertex
        if (KeyCodeTranslator.isKeyPressed(GLFW.GLFW_KEY_ESCAPE)) {
            if (vertexSelectionState.hasSelection()) {
                // Clear selection
                vertexSelectionState.clearSelection();
                vertexRenderer.clearSelection();
                logger.debug("Vertex selection cleared (ESC key pressed)");
                return true;
            }
        }

        // Handle mouse click for vertex selection
        if (context.mouseInBounds && context.mouseClicked) {
            int hoveredVertex = vertexRenderer.getHoveredVertexIndex();

            if (hoveredVertex >= 0) {
                // Clicking on a hovered vertex
                Vector3f vertexPosition = vertexRenderer.getVertexPosition(hoveredVertex);
                if (vertexPosition != null) {
                    if (vertexSelectionState.isSelected(hoveredVertex)) {
                        // Click on selected → unselect it
                        vertexSelectionState.toggleVertex(hoveredVertex, vertexPosition);
                        vertexRenderer.updateSelectionSet(vertexSelectionState.getSelectedVertexIndices());
                        logger.debug("Vertex {} unselected (now {} selected)",
                                hoveredVertex, vertexSelectionState.getSelectionCount());
                    } else {
                        // Click on unselected → add to selection (multi-select)
                        vertexSelectionState.toggleVertex(hoveredVertex, vertexPosition);
                        vertexRenderer.updateSelectionSet(vertexSelectionState.getSelectedVertexIndices());
                        logger.debug("Vertex {} added to selection (now {} selected)",
                                hoveredVertex, vertexSelectionState.getSelectionCount());
                    }
                    return true; // Block lower-priority controllers
                }
            }
            // Clicking on empty space → do nothing (use ESC to clear selection)
        }

        return false; // No vertex input handled
    }

    /**
     * Update vertex hover detection.
     */
    private void updateVertexHover(InputContext context) {
        if (vertexRenderer == null || !vertexRenderer.isInitialized() || !vertexRenderer.isEnabled()) {
            return;
        }

        // Get model matrix for proper vertex transformation
        Matrix4f modelMatrix = (transformState != null)
                ? transformState.getTransformMatrix()
                : new Matrix4f(); // Identity if no transform state

        // Update vertex hover with camera matrices AND model matrix for raycasting
        vertexRenderer.handleMouseMove(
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
