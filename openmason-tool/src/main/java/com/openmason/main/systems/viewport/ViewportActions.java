package com.openmason.main.systems.viewport;

import com.openmason.engine.rendering.viewer.camera.ViewerCamera;
import com.openmason.main.systems.ViewportController;
import com.openmason.main.systems.menus.preferences.PreferencesManager;
import com.openmason.main.systems.services.commands.ModelCommandHistory;
import com.openmason.main.systems.viewport.state.EditModeManager;
import com.openmason.engine.rendering.viewer.gizmo.GizmoState;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

/**
 * Handles all viewport business logic and operations.
 */
public class ViewportActions {

    private static final Logger logger = LoggerFactory.getLogger(ViewportActions.class);

    private final ViewportController viewport;
    private final ViewportUIState state;
    private final PreferencesManager preferencesManager;

    /**
     * Constructor with dependency injection.
     */
    public ViewportActions(ViewportController viewport, ViewportUIState state, PreferencesManager preferencesManager) {
        this.viewport = viewport;
        this.state = state;
        this.preferencesManager = preferencesManager;
    }

    // ========== Undo/Redo ==========

    /**
     * Undo the last model editing operation (Ctrl+Z).
     */
    public void undo() {
        // In weight paint mode Ctrl+Z steps the skin history (brush strokes, weight operations).
        if (viewport != null && viewport.getWeightPaintState().isActive()) {
            viewport.getSkinHistory().undo();
            return;
        }
        ModelCommandHistory history = viewport.getCommandHistory();
        if (history != null && history.canUndo()) {
            history.undo();
        }
    }

    /**
     * Redo the last undone model editing operation (Ctrl+Y).
     */
    public void redo() {
        if (viewport != null && viewport.getWeightPaintState().isActive()) {
            viewport.getSkinHistory().redo();
            return;
        }
        ModelCommandHistory history = viewport.getCommandHistory();
        if (history != null && history.canRedo()) {
            history.redo();
        }
    }

    // ========== View Mode Operations ==========

    public void updateViewMode() {
        String viewMode = state.getCurrentViewMode();
        ViewerCamera viewportCamera = viewport.getCamera();

        switch (viewMode.toLowerCase()) {
            case "front" -> {
                viewportCamera.setYaw(0.0f);
                viewportCamera.setPitch(0.0f);
            }
            case "side" -> {
                viewportCamera.setYaw(90.0f);
                viewportCamera.setPitch(0.0f);
            }
            case "top" -> {
                viewportCamera.setYaw(0.0f);
                viewportCamera.setPitch(-90.0f);
            }
            case "bottom" -> {
                viewportCamera.setYaw(0.0f);
                viewportCamera.setPitch(90.0f);
            }
            case "isometric" -> {
                viewportCamera.setYaw(45.0f);
                viewportCamera.setPitch(-30.0f);
            }
            default -> logger.warn("Unknown view mode: {}", viewMode);
        }

        updateCameraStateFromViewport();
    }

    public void resetView() {
        logger.info("Resetting viewport view");
        viewport.getCamera().reset();
        updateCameraStateFromViewport();
        state.getCurrentViewModeIndex().set(0); // Reset to perspective
    }

    public void fitToView() {
        logger.info("Fitting view to model");
        viewport.getCamera().setYaw(45.0f);
        viewport.getCamera().setPitch(-30.0f);
        updateCameraStateFromViewport();
    }

    // ========== Render Mode Operations ==========

    public void updateRenderMode() {
        String renderMode = state.getCurrentRenderMode();
        boolean unrendered = "unrendered".equals(renderMode.toLowerCase());

        state.getUnrenderedMode().set(unrendered);
        viewport.setUnrenderedMode(unrendered);
    }

    public void toggleUnrendered() {
        boolean newMode = !state.getUnrenderedMode().get();
        state.getUnrenderedMode().set(newMode);
        viewport.setUnrenderedMode(newMode);
        logger.info("Unrendered mode: {}", newMode);

        // Update render mode combo to match
        if (newMode) {
            state.getCurrentRenderModeIndex().set(1); // Unrendered
        } else {
            state.getCurrentRenderModeIndex().set(0); // Textured
        }
    }

    // ========== Visibility Toggle Operations ==========

    public void toggleGrid() {
        boolean visible = state.getGridVisible().get();
        logger.info("Grid visibility: {}", visible);
        viewport.setShowGrid(visible);
    }

    public void toggleAxes() {
        boolean visible = state.getAxesVisible().get();
        logger.info("Axes visibility: {}", visible);
        viewport.setAxesVisible(visible);
    }

    public void toggleGridSnapping() {
        boolean enabled = state.getGridSnappingEnabled().get();
        logger.info("Grid snapping: {}", enabled);
        viewport.setGridSnappingEnabled(enabled);

        // Persist to preferences
        preferencesManager.setGridSnappingEnabled(enabled);
    }

    public void toggleShowVertices() {
        boolean show = state.getShowVertices().get();
        viewport.setShowVertices(show);
    }

    // ========== Camera Operations ==========

    public void updateCameraMode() {
        String cameraMode = state.getCurrentCameraMode();
        ViewerCamera camera = viewport.getCamera();

        switch (cameraMode.toLowerCase()) {
            case "arcball" -> camera.setCameraMode(ViewerCamera.CameraMode.ARCBALL);
            case "first-person" -> camera.setCameraMode(ViewerCamera.CameraMode.FIRST_PERSON);
            default -> logger.warn("Unknown camera mode: {}", cameraMode);
        }
    }

    public void updateCameraDistance() {
        float distance = state.getCameraDistance().get();
        logger.debug("Camera distance updated: {}", distance);
        viewport.getCamera().setDistance(distance);
    }

    public void updateCameraPitch() {
        float pitch = state.getCameraPitch().get();
        logger.debug("Camera pitch updated: {}", pitch);
        viewport.getCamera().setPitch(pitch);
    }

    public void updateCameraYaw() {
        float yaw = state.getCameraYaw().get();
        logger.debug("Camera yaw updated: {}", yaw);
        viewport.getCamera().setYaw(yaw);
    }

    public void updateCameraFOV() {
        float fov = state.getCameraFOV().get();
        logger.debug("Camera FOV updated: {}", fov);
        viewport.getCamera().setFov(fov);
    }

    public void resetCamera() {
        logger.info("Resetting camera to defaults");
        state.resetCameraState();
        viewport.getCamera().reset();
    }

    public void updateCameraStateFromViewport() {
        // Sync UI state with actual camera state
        ViewerCamera viewportCamera = viewport.getCamera();
        state.updateCameraState(
            viewportCamera.getDistance(),
            viewportCamera.getPitch(),
            viewportCamera.getYaw(),
            viewportCamera.getFov()
        );
    }

    // ========== Transform Gizmo Operations ==========

    public void toggleGizmo() {
        boolean currentState = viewport.isGizmoEnabled();
        boolean newState = !currentState;

        // In auto-show mode, Ctrl+T acts as a temporary override
        com.openmason.engine.rendering.viewer.gizmo.GizmoState gizmoState = viewport.getGizmoState();
        if (gizmoState.getDisplayMode() == com.openmason.engine.rendering.viewer.gizmo.GizmoDisplayMode.AUTO_SHOW_ON_SELECT) {
            gizmoState.setManualOverrideActive(true);
        }

        viewport.setGizmoEnabled(newState);
        logger.info("Transform gizmo toggled: {}", newState);
    }

    public void setGizmoMode(GizmoState.Mode mode) {
        viewport.setGizmoMode(mode);
        logger.info("Switched to {} mode", mode);
    }

    public void toggleUniformScaling() {
        boolean currentState = viewport.getGizmoUniformScaling();
        viewport.setGizmoUniformScaling(!currentState);
        logger.info("Uniform scaling toggled: {}", !currentState);
    }

    // ========== Rendering Settings ==========

    public void applyRenderingSettings() {
        logger.info("Applying rendering settings");
        // Future implementation for applying rendering quality settings
    }

    // ========== Weight Paint (Ctrl+Shift+P) ==========

    /** Toggle weight paint mode (the rigging pane's Skin section shows the brush controls). */
    public void toggleWeightPaint() {
        if (viewport == null) return;
        viewport.getWeightPaintState().toggle();
        logger.debug("Weight paint {}", viewport.getWeightPaintState().isActive() ? "on" : "off");
    }

    // ========== Box Select (B Key) ==========

    /**
     * Toggle box select from keybind (B key).
     * Blender-style: Press B, then drag a rectangle to select; Esc or B cancels.
     * Works in Vertex or Face edit mode.
     */
    public void toggleBoxSelect() {
        if (!EditModeManager.getInstance().isEditingAllowed()) {
            logger.debug("Box select requires an active edit mode");
            return;
        }
        viewport.toggleBoxSelect();
    }

}
