package com.openmason.main.systems.menus.textureCreator.coordinators;

import com.openmason.main.systems.menus.textureCreator.TextureCreatorController;
import com.openmason.main.systems.menus.textureCreator.TextureCreatorState;
import com.openmason.main.systems.menus.textureCreator.tools.ToolSet;
import com.openmason.main.systems.menus.textureCreator.tools.DrawingTool;
import com.openmason.main.systems.menus.textureCreator.tools.move.MoveToolController;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

/**
 * Coordinates tool state transitions and management.
 */
public class ToolCoordinator {
    private static final Logger logger = LoggerFactory.getLogger(ToolCoordinator.class);

    private final TextureCreatorState state;
    private final ToolSet toolSet;
    private TextureCreatorController controller;  // Set after construction to avoid circular dependency
    private PasteCoordinator pasteCoordinator;    // Set after construction to avoid circular dependency

    /**
     * Create tool coordinator.
     */
    public ToolCoordinator(TextureCreatorState state, ToolSet toolSet) {
        this.state = state;
        this.toolSet = toolSet;
    }

    /**
     * Set controller and paste coordinator.
     */
    public void setDependencies(TextureCreatorController controller, PasteCoordinator pasteCoordinator) {
        this.controller = controller;
        this.pasteCoordinator = pasteCoordinator;
    }

    /**
     * Switch to a specific tool.
     */
    public void switchToTool(DrawingTool tool) {
        if (tool == null) {
            logger.warn("Attempted to switch to null tool");
            return;
        }

        state.setCurrentTool(tool);
        toolSet.setCurrentTool(tool);
        logger.debug("Switched to tool: {}", tool.getClass().getSimpleName());
    }

    /**
     * Switch to the grabber tool (default navigation tool).
     */
    public void switchToGrabberTool() {
        toolSet.getTools().stream()
            .filter(t -> t.getClass().getSimpleName().equals("GrabberTool"))
            .findFirst()
            .ifPresentOrElse(
                this::switchToTool,
                () -> logger.warn("Grabber tool not found")
            );
    }

    /**
     * Switch to move tool.
     * Used for paste operations and manual selection movement.
     */
    public void switchToMoveTool() {
        toolSet.getTools().stream()
            .filter(t -> t.getClass().getSimpleName().equals("MoveToolController"))
            .findFirst()
            .ifPresentOrElse(
                this::switchToTool,
                () -> logger.warn("Move tool not found")
            );
    }

    /**
     * Get the move tool instance.
     *
     * @return move tool or null if not found
     */
    public MoveToolController getMoveTool() {
        return toolSet.getMoveToolInstance();
    }

    /**
     * Get the current tool.
     */
    public DrawingTool getCurrentTool() {
        return toolSet.getCurrentTool();
    }

    /**
     * Handle Enter key for tool commit.
     * Extracted from main UI to keep tool-specific logic in tool coordinator.
     */
    public void handleEnterKey() {
        if (!(getCurrentTool() instanceof MoveToolController moveTool)) return;

        if (!moveTool.isActive() || moveTool.getPendingCommand() == null) return;

        var pendingCmd = moveTool.getPendingCommand();
        if (!pendingCmd.hasChanges()) return;

        controller.getCommandHistory().executeCommand(pendingCmd);

        var transformedSelection = pendingCmd.getTransformedSelection();
        if (transformedSelection != null) {
            state.setCurrentSelection(transformedSelection);
        }

        moveTool.clearPendingCommand();
        moveTool.reset();
        controller.notifyLayerModified();

        if (pasteCoordinator.isPasteSessionActive()) {
            pasteCoordinator.commitPaste();
        } else {
            switchToGrabberTool();
        }
    }

    /**
     * Deselect everything (Ctrl+D / Edit → Deselect All).
     * Unlike Escape, a pending move or paste is committed first so the pixels stay
     * where the user put them; ignored mid-drag while the move tool holds the mouse.
     */
    public void deselectAll() {
        DrawingTool tool = getCurrentTool();
        if (tool instanceof MoveToolController moveTool && moveTool.isMouseCaptured()) {
            return;
        }

        if (pasteCoordinator.isPasteSessionActive()) {
            pasteCoordinator.commitPaste();
        } else if (tool instanceof MoveToolController moveTool && moveTool.isActive()) {
            var pendingCmd = moveTool.getPendingCommand();
            if (pendingCmd != null && pendingCmd.hasChanges()) {
                handleEnterKey();
            } else {
                moveTool.cancelAndReset(controller.getActiveLayerCanvas());
            }
        }

        state.clearSelection();
    }

    /**
     * Before the active texture document changes or closes: a floating move or paste is committed
     * into the document it belongs to (pixels stay where the user put them, one undo entry there),
     * so nothing carries over into the next document. The selection stays with its document.
     */
    public void settlePendingTransform() {
        DrawingTool tool = getCurrentTool();
        if (tool instanceof MoveToolController moveTool && moveTool.isMouseCaptured()) {
            moveTool.forceReleaseMouse();
        }
        if (pasteCoordinator != null && pasteCoordinator.isPasteSessionActive()) {
            pasteCoordinator.commitPaste();
        } else if (tool instanceof MoveToolController moveTool && moveTool.isActive()) {
            var pendingCmd = moveTool.getPendingCommand();
            if (pendingCmd != null && pendingCmd.hasChanges()) {
                handleEnterKey();
            } else {
                moveTool.cancelAndReset(controller.getActiveLayerCanvas());
            }
        }
    }

    /**
     * Handle Escape key for tool cancel.
     * Extracted from main UI to keep tool-specific logic in tool coordinator.
     */
    public void handleEscapeKey() {
        if (getCurrentTool() instanceof MoveToolController moveTool) {

            if (moveTool.isMouseCaptured()) {
                moveTool.forceReleaseMouse();
                return;
            }

            if (moveTool.isActive()) {
                moveTool.cancelAndReset(controller.getActiveLayerCanvas());

                if (pasteCoordinator.isPasteSessionActive()) {
                    pasteCoordinator.cancelPaste();
                } else {
                    state.clearSelection();
                }
                return;
            }
        }

        state.clearSelection();
    }
}
