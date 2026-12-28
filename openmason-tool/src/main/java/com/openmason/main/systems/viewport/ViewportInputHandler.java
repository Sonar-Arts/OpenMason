package com.openmason.main.systems.viewport;

import com.openmason.engine.rendering.viewer.camera.ViewerCamera;
import com.openmason.engine.modeling.EditableModel;
import com.openmason.engine.rendering.viewer.gizmo.rendering.GizmoRenderer;
import com.openmason.main.systems.viewport.input.*;
import com.openmason.main.systems.viewport.state.FaceSelectionState;
import com.openmason.engine.rendering.viewer.transform.TransformState;
import com.openmason.main.systems.viewport.state.VertexSelectionState;
import com.openmason.main.systems.rendering.model.editing.subrenders.face.FaceRenderer;
import com.openmason.main.systems.rendering.model.editing.subrenders.face.operations.FaceInputController;
import com.openmason.main.systems.rendering.model.editing.subrenders.vertex.VertexRenderer;
import imgui.ImGui;
import imgui.ImVec2;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

/**
 * Main controller for viewport input handling.
 * Orchestrates specialized sub-controllers using priority-based routing.
 */
public class ViewportInputHandler {

    private static final Logger logger = LoggerFactory.getLogger(ViewportInputHandler.class);

    // Camera reference (legacy for compatibility)
    private final ViewerCamera viewportCamera;

    // Sub-controllers
    private final MouseCaptureManager mouseCaptureManager;
    private final CameraInputController cameraController;
    private final GizmoInputController gizmoController;
    private final VertexInputController vertexController;
    private final FaceInputController faceController;
    private final BoxSelectController boxSelectController;
    private final WeightPaintController weightPaintController = new WeightPaintController();

    // Last known viewport hover state, captured during handleInput (inside the viewport window's
    // Begin/End). Consulted by handleKeyboardInput, which runs outside the window where per-window
    // hover/focus queries are invalid — prevents keyboard (e.g. WASD) bleed when another window has focus.
    private boolean lastViewportHovered = false;

    public ViewportInputHandler(ViewerCamera viewportCamera) {
        this.viewportCamera = viewportCamera;

        // Initialize sub-controllers
        this.mouseCaptureManager = new MouseCaptureManager();
        this.cameraController = new CameraInputController(viewportCamera, mouseCaptureManager);
        this.gizmoController = new GizmoInputController();
        this.vertexController = new VertexInputController();
        this.faceController = new FaceInputController();
        this.boxSelectController = new BoxSelectController();
    }

    /**
     * Set the GLFW window handle for mouse capture functionality.
     */
    public void setWindowHandle(long windowHandle) {
        mouseCaptureManager.setWindowHandle(windowHandle);
    }

    /**
     * Set the gizmo renderer for transform interaction.
     */
    public void setGizmoRenderer(GizmoRenderer gizmoRenderer) {
        gizmoController.setGizmoRenderer(gizmoRenderer);
    }

    /**
     * Set the vertex renderer for vertex hover detection.
     */
    public void setVertexRenderer(VertexRenderer vertexRenderer) {
        vertexController.setVertexRenderer(vertexRenderer);
        faceController.setVertexRenderer(vertexRenderer); // Face controller needs vertex renderer for priority
        gizmoController.setVertexRenderer(vertexRenderer); // Gizmo controller needs vertex renderer for priority
        boxSelectController.setVertexRenderer(vertexRenderer); // Box select needs it for vertex positions
    }

    /**
     * Set the vertex selection state for vertex manipulation.
     */
    public void setVertexSelectionState(VertexSelectionState vertexSelectionState) {
        vertexController.setVertexSelectionState(vertexSelectionState);
        boxSelectController.setVertexSelectionState(vertexSelectionState);
    }

    /**
     * Set the face renderer for face hover detection.
     */
    public void setFaceRenderer(FaceRenderer faceRenderer) {
        faceController.setFaceRenderer(faceRenderer);
        gizmoController.setFaceRenderer(faceRenderer); // Gizmo controller needs face renderer for priority
        boxSelectController.setFaceRenderer(faceRenderer); // Box select needs it for face positions
    }

    /**
     * Set the face selection state for face manipulation.
     */
    public void setFaceSelectionState(FaceSelectionState faceSelectionState) {
        faceController.setFaceSelectionState(faceSelectionState);
        boxSelectController.setFaceSelectionState(faceSelectionState);
    }

    /**
     * Set the transform state for model matrix access.
     */
    public void setTransformState(TransformState transformState) {
        vertexController.setTransformState(transformState);
        faceController.setTransformState(transformState);
        boxSelectController.setTransformState(transformState);
    }

    /**
     * Set the editable model for box-select face identities.
     */
    public void setModelRenderer(EditableModel modelRenderer) {
        boxSelectController.setModelRenderer(modelRenderer);
    }

    /**
     * Wire the weight-paint brush (rigging pane Skin section / Ctrl+Shift+P) to its state, the skin
     * authoring facade, the skin undo history and the model transform.
     */
    public void setWeightPaint(com.openmason.main.systems.skeleton.WeightPaintState state,
                               java.util.function.Supplier<com.openmason.main.systems.skeleton.SkinAuthoring> authoring,
                               com.openmason.main.systems.skeleton.SkinCommandHistory history,
                               TransformState transformState) {
        weightPaintController.wire(state, authoring, history, transformState);
    }

    /** True while weight paint mode is on. */
    public boolean isWeightPaintActive() {
        return weightPaintController.isActive();
    }

    /**
     * Toggle box select on/off (B key).
     * Delegates to BoxSelectController.
     */
    public void toggleBoxSelect() {
        boxSelectController.toggle();
    }

    /**
     * @return true if box select is currently active (armed or dragging)
     */
    public boolean isBoxSelectActive() {
        return boxSelectController.isActive();
    }

    /**
     * @return The active box select rect (viewport-relative {minX, minY, maxX, maxY}), or null
     */
    public float[] getBoxSelectRect() {
        return boxSelectController.getActiveRect();
    }

    /**
     * Handle input for camera controls with priority-based routing.
     *
     * Priority System: camera drag > weight paint > box select > vertex > face > gizmo > camera
     * - Vertex selection: Most precise selection
     * - Face selection: Surface selection
     * - Gizmo: General transformation tool
     * - Camera (lowest): Fallback for navigation
     */
    public void handleInput(ImVec2 imagePos, float imageWidth, float imageHeight, boolean viewportHovered) {
        if (viewportCamera == null) {
            logger.warn("Camera is null - cannot handle input");
            return;
        }

        // Remember hover state for the keyboard path (runs outside the viewport window).
        this.lastViewportHovered = viewportHovered;

        // Check if ImGui wants to capture mouse
        boolean wantCapture = ImGui.getIO().getWantCaptureMouse();

        // Get mouse state
        ImVec2 mousePos = ImGui.getIO().getMousePos();

        // Calculate viewport-relative mouse coordinates
        float viewportMouseX = mousePos.x - imagePos.x;
        float viewportMouseY = mousePos.y - imagePos.y;

        // Check if mouse is within viewport bounds.
        // viewportHovered (ImGui.isWindowHovered) is ANDed in so that an overlapping window
        // (e.g. the Texture Editor) occluding the viewport's screen rectangle does NOT count as
        // in-bounds. This is the single authoritative gate: every controller keys interaction
        // starts off mouseInBounds, so input can never bleed through an occluding window. Active
        // drags continue via their own isDragging() signals (mouseInBounds is already false during
        // captured drags), so this does not interrupt in-progress operations.
        boolean mouseInBounds = viewportHovered && !mouseCaptureManager.isMouseCaptured() && (mousePos.x >= imagePos.x &&
                mousePos.x < imagePos.x + imageWidth &&
                mousePos.y >= imagePos.y &&
                mousePos.y < imagePos.y + imageHeight);

        // Only respect WantCaptureMouse if mouse is NOT in viewport bounds or we're not actively dragging
        if (wantCapture && !mouseInBounds && !cameraController.isDragging()) {
            if (cameraController.isDragging()) {
                cameraController.stopDragging();
            }
            return;
        }

        // Build input context for sub-controllers
        InputContext context = new InputContext(
                viewportMouseX,
                viewportMouseY,
                mouseInBounds,
                viewportHovered,
                ImGui.isMouseClicked(0),
                ImGui.isMouseDown(0),
                ImGui.isMouseReleased(0),
                ImGui.getIO().getMouseWheel(),
                ImGui.getIO().getMouseDelta(),
                ImGui.isMouseClicked(2),
                ImGui.isMouseDown(2),
                ImGui.isMouseReleased(2),
                (int) imageWidth,
                (int) imageHeight,
                viewportCamera.getViewMatrix(),
                viewportCamera.getProjectionMatrix(),
                ImGui.getIO().getKeyShift(),
                ImGui.getIO().getKeyCtrl(),
                ImGui.getIO().getKeyAlt()
        );

        // ========== Priority-Based Input Routing ==========

        // CRITICAL: If camera is already dragging, it maintains priority until drag ends
        // This prevents other controllers from interrupting an active camera drag
        if (cameraController.isDragging()) {
            cameraController.handleInput(context);
            return; // Camera drag in progress, block all other controllers
        }

        // Priority 0: Weight paint (modal while on): a press on the mesh paints; anything else
        // (press off the mesh, Alt+drag, wheel) goes straight to the camera, never to selection.
        if (weightPaintController.isActive() || weightPaintController.isStroking()) {
            if (!weightPaintController.handleInput(context)) {
                cameraController.handleInput(context);
            }
            return;
        }

        // Priority 1: Box select (modal, consumes all input while armed/dragging)
        if (boxSelectController.handleInput(context)) {
            return; // Box select handled input, block all lower-priority controllers
        }

        // Priority 2: Vertex
        // Vertex selection gets highest priority (most precise selection)
        if (vertexController.handleInput(context)) {
            return; // Vertex handled input, block all lower-priority controllers
        }

        // Priority 3: Face
        // Face selection (surface selection, lower than vertex)
        if (faceController.handleInput(context)) {
            return; // Face handled input, block gizmo and camera
        }

        // Priority 4: Gizmo
        // Gizmo transformation (general tool, lower priority than precise editing)
        if (gizmoController.handleInput(context)) {
            return; // Gizmo handled input, block camera
        }

        // Priority 5: Camera (lowest, fallthrough)
        // Camera is always available as fallback if no other controller handled input
        cameraController.handleInput(context);
    }

    /**
     * Handle keyboard input for camera controls.
     * Delegates to camera controller for first-person movement.
     */
    public void handleKeyboardInput(float deltaTime) {
        // Only drive the camera from the keyboard when the viewport was the hovered window last
        // frame. Prevents WASD/Space/Ctrl bleed-through while another window (e.g. Texture Editor)
        // has focus. CameraInputController additionally guards on ImGui text/keyboard capture.
        if (!lastViewportHovered) {
            return;
        }

        // Box select owns the keyboard while armed or dragging.
        if (boxSelectController.isActive()) {
            return;
        }

        cameraController.handleKeyboardInput(deltaTime);
    }

    /**
     * Reset the input handler state.
     */
    public void reset() {
        cameraController.reset();
    }

    /**
     * Cleanup resources when the input handler is no longer needed.
     */
    public void cleanup() {
        reset();
    }

    // Getters for compatibility with existing code

    public boolean isDragging() {
        return cameraController.isDragging();
    }

}
