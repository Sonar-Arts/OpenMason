package com.openmason.main.systems.viewport.state;

import com.openmason.main.systems.rendering.model.editing.subrenders.vertex.VertexRenderer;
import com.openmason.main.systems.rendering.model.editing.subrenders.face.FaceRenderer;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

/**
 * Singleton manager for the current editing mode.
 * Controls which geometry type (vertex, face) can be selected and edited.
 * Clears selections when switching modes.
 * Follows Single Responsibility Principle - only manages edit mode state.
 */
public final class EditModeManager {

    private static final Logger logger = LoggerFactory.getLogger(EditModeManager.class);

    private static final EditModeManager INSTANCE = new EditModeManager();

    private EditMode currentMode = EditMode.NONE;

    // Selection states for clearing on mode switch
    private VertexSelectionState vertexSelectionState;
    private FaceSelectionState faceSelectionState;

    // Renderers for visual updates on mode switch
    private VertexRenderer vertexRenderer;
    private FaceRenderer faceRenderer;

    private EditModeManager() {
    }

    /**
     * Gets the singleton instance.
     *
     * @return The EditModeManager instance
     */
    public static EditModeManager getInstance() {
        return INSTANCE;
    }

    /**
     * Gets the current editing mode.
     *
     * @return The current EditMode
     */
    public EditMode getCurrentMode() {
        return currentMode;
    }

    /**
     * Sets selection states and renderers for clearing on mode switch.
     * Should be called during viewport initialization.
     */
    public void setSelectionComponents(VertexSelectionState vertexState, FaceSelectionState faceState,
                                        VertexRenderer vRenderer, FaceRenderer fRenderer) {
        this.vertexSelectionState = vertexState;
        this.faceSelectionState = faceState;
        this.vertexRenderer = vRenderer;
        this.faceRenderer = fRenderer;
        logger.debug("Selection components set in EditModeManager");
    }

    /**
     * Clears all selections (vertex, face).
     * Called when switching edit modes to start fresh.
     */
    private void clearAllSelections() {
        if (vertexSelectionState != null) {
            vertexSelectionState.clearSelection();
        }
        if (faceSelectionState != null) {
            faceSelectionState.clearSelection();
        }

        // Update visual state
        if (vertexRenderer != null) {
            vertexRenderer.clearSelection();
        }
        if (faceRenderer != null) {
            faceRenderer.clearSelection();
        }

        logger.debug("Cleared all selections on mode switch");
    }

    /**
    * Cycles to the next editing mode: NONE -> VERTEX -> FACE -> NONE
    * Clears all selections before switching.
    */
    public void cycleMode() {
        // Clear all selections when switching modes
        clearAllSelections();

        EditMode previousMode = currentMode;
        currentMode = currentMode.next();
        logger.debug("Edit mode changed: {} -> {}", previousMode.getDisplayName(), currentMode.getDisplayName());
    }

    /**
     * Sets the editing mode directly.
     * Clears all selections before switching.
     *
     * @param mode The mode to set
     */
    public void setMode(EditMode mode) {
        if (mode == null) {
            throw new IllegalArgumentException("EditMode cannot be null");
        }
        if (currentMode != mode) {
            // Clear all selections when switching modes
            clearAllSelections();

            EditMode previousMode = currentMode;
            currentMode = mode;
            logger.debug("Edit mode set: {} -> {}", previousMode.getDisplayName(), currentMode.getDisplayName());
        }
    }

    /**
     * Checks if editing is allowed for vertices.
     *
     * @return true if current mode is VERTEX
     */
    public boolean isVertexEditingAllowed() {
        return currentMode == EditMode.VERTEX;
    }

    /**
     * Checks if editing is allowed for faces.
     *
     * @return true if current mode is FACE
     */
    public boolean isFaceEditingAllowed() {
        return currentMode == EditMode.FACE;
    }

    /**
     * Checks if any editing is allowed.
     *
     * @return true if current mode is not NONE
     */
    public boolean isEditingAllowed() {
        return currentMode != EditMode.NONE;
    }
}
