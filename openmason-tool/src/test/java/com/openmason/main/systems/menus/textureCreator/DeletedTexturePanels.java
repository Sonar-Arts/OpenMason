package com.openmason.main.systems.menus.textureCreator;

import com.openmason.main.systems.menus.textureCreator.canvas.CanvasState;
import com.openmason.main.systems.menus.textureCreator.canvas.PixelCanvas;
import com.openmason.main.systems.menus.textureCreator.color.ColorUtils;
import com.openmason.main.systems.menus.textureCreator.commands.CommandHistory;
import com.openmason.main.systems.menus.textureCreator.commands.DrawCommand;
import com.openmason.main.systems.menus.textureCreator.filters.noise.NoiseConfig;
import com.openmason.main.systems.menus.textureCreator.filters.noise.NoiseFilter;
import com.openmason.main.systems.menus.textureCreator.filters.noise.NoiseGenerator;
import com.openmason.main.systems.menus.textureCreator.filters.noise.SimplexNoiseGenerator;
import com.openmason.main.systems.menus.textureCreator.filters.noise.ValueNoiseGenerator;
import com.openmason.main.systems.menus.textureCreator.filters.noise.WhiteNoiseGenerator;
import com.openmason.main.systems.menus.textureCreator.layers.Layer;
import com.openmason.main.systems.menus.textureCreator.layers.LayerManager;
import com.openmason.main.systems.menus.textureCreator.selection.SelectionRegion;
import com.openmason.main.systems.menus.textureCreator.tools.ColorPickerTool;
import com.openmason.main.systems.menus.textureCreator.tools.DrawingTool;
import com.openmason.main.systems.menus.textureCreator.tools.SelectionBrushTool;
import com.openmason.main.systems.menus.textureCreator.tools.grabber.GrabberTool;
import com.openmason.main.systems.menus.textureCreator.tools.move.MoveToolController;
import com.openmason.main.systems.menus.textureCreator.tools.selection.SelectionTool;
import imgui.ImGui;
import imgui.ImVec2;

import java.util.HashMap;
import java.util.Map;
import java.util.function.Consumer;
import java.util.function.IntConsumer;
import java.util.function.Supplier;

/**
 * What {@link TextureStepsFixtureTest} drives the tools with: the logic of the Java Texture Editor's panels, which are gone (#208),
 * copied as it was. The recorded answers were made through it, so it is never changed.
 */
final class DeletedTexturePanels {

    private DeletedTexturePanels() {
    }

    /** The mouse on the canvas: {@code CanvasPanel}. */
    static final class Canvas {
        Runnable onDrawCallback;
        IntConsumer onColorPickedCallback, onColorUsedCallback;
        Consumer<SelectionRegion> onSelectionCreatedCallback;

        private boolean wasMouseDown = false;
        private boolean strokeActive = false;
        private int strokeButton = -1; // ImGui mouse button that owns the current stroke, -1 = none
        private DrawCommand currentDrawCommand = null;

        /**
         * Handle mouse input for drawing and canvas navigation.
         *
         * @param canvas pixel canvas
         * @param canvasState view state
         * @param currentTool current drawing tool
         * @param currentColor current color
         * @param canvasRegionMin canvas display region start position
         * @param commandHistory command history for undo/redo
         */
        void handleInput(PixelCanvas canvas, CanvasState canvasState,
                                DrawingTool currentTool, int currentColor,
                                ImVec2 canvasRegionMin, CommandHistory commandHistory) {

            // Check if mouse is hovering over canvas area
            if (!ImGui.isWindowHovered()) {
                return;
            }

            // Get mouse position and keyboard state
            ImVec2 mousePos = ImGui.getMousePos();
            boolean leftMouseDown = ImGui.isMouseDown(0);   // Left button for drawing
            boolean rightMouseDown = ImGui.isMouseDown(1);  // Right button deselects with the Selection Brush
            boolean middleMouseDown = ImGui.isMouseDown(2); // Middle button for panning
            float mouseWheel = ImGui.getIO().getMouseWheel();
            boolean shiftHeld = ImGui.getIO().getKeyShift(); // Shift key for constrained operations
            boolean ctrlHeld = ImGui.getIO().getKeyCtrl();
            boolean altHeld = ImGui.getIO().getKeyAlt();

            // Handle zoom with mouse wheel
            if (mouseWheel != 0.0f) {
                if (mouseWheel > 0) {
                    canvasState.zoomIn(1.2f);
                } else {
                    canvasState.zoomOut(1.2f);
                }
            }

            // Handle panning with middle mouse button OR grabber tool with left mouse button
            boolean grabberToolActive = (currentTool instanceof GrabberTool) && ((GrabberTool) currentTool).isActive();
            boolean shouldPan = middleMouseDown || (leftMouseDown && grabberToolActive);

            if (shouldPan) {
                if (!canvasState.isPanning()) {
                    canvasState.startPanning(mousePos.x, mousePos.y);
                } else {
                    canvasState.updatePanning(mousePos.x, mousePos.y);
                }
            } else if (canvasState.isPanning()) {
                canvasState.stopPanning();
            }

            // The first button pressed owns the stroke until it is released; the other is ignored.
            // Only the Selection Brush strokes with the right button (always subtracting).
            if (!wasMouseDown) {
                if (leftMouseDown) {
                    strokeButton = 0;
                } else if (rightMouseDown && currentTool instanceof SelectionBrushTool) {
                    strokeButton = 1;
                } else {
                    strokeButton = -1;
                }
            }
            boolean strokeButtonDown = strokeButton >= 0 && ImGui.isMouseDown(strokeButton);

            // Handle drawing with the stroke button
            if (strokeButtonDown && currentTool != null && !canvasState.isPanning()) {
                // Update modifier keys for move tool
                if (currentTool instanceof MoveToolController) {
                    ((MoveToolController) currentTool).setModifierKeys(shiftHeld);
                } else if (currentTool instanceof SelectionBrushTool brush) {
                    if (strokeButton == 1) {
                        brush.useSubtractStroke();
                    } else {
                        brush.updateModifierState(ctrlHeld, altHeld);
                    }
                }

                // Convert screen coordinates to canvas pixel coordinates
                int[] canvasCoords = new int[2];
                boolean validCoords = canvasState.screenToCanvasCoords(
                    mousePos.x, mousePos.y,
                    canvasRegionMin.x, canvasRegionMin.y,
                    canvasCoords
                );

                // For move tool, allow coordinates outside canvas bounds (for scaling to edges)
                // For other tools, constrain to canvas bounds
                boolean allowOutOfBounds = currentTool instanceof MoveToolController;
                boolean coordsValid = validCoords && (allowOutOfBounds || canvas.isValidCoordinate(canvasCoords[0], canvasCoords[1]));

                if (coordsValid) {
                    // Start a new stroke on the first in-bounds sample, even if the button was
                    // already pressed outside the canvas. Without this, the very first onMouseDrag
                    // would interpolate a line from the tool's stale lastX/lastY (or the previous
                    // in-bounds position) to the canvas-edge entry point, painting a long streak.
                    if (!strokeActive) {
                        currentDrawCommand = new DrawCommand(canvas, currentTool.getName());
                        currentTool.onMouseDown(canvasCoords[0], canvasCoords[1], currentColor, canvas, currentDrawCommand);
                        strokeActive = true;
                    } else {
                        currentTool.onMouseDrag(canvasCoords[0], canvasCoords[1], currentColor, canvas, currentDrawCommand);
                    }

                    // Notify that drawing occurred
                    if (onDrawCallback != null) {
                        onDrawCallback.run();
                    }
                }
            }

            // Mouse button released
            if (wasMouseDown && !strokeButtonDown && currentTool != null) {
                strokeActive = false;
                currentTool.onMouseUp(currentColor, canvas, currentDrawCommand);

                // Handle color picker tool
                if (currentTool instanceof ColorPickerTool colorPicker) {
                    int pickedColor = colorPicker.getPickedColor();
                    if (onColorPickedCallback != null) {
                        onColorPickedCallback.accept(pickedColor);
                    }
                }
                // Handle selection tools (rectangle, ellipse, lasso, etc.)
                else if (currentTool instanceof SelectionTool selectionTool) {

                    // Handle selection creation/update
                    if (selectionTool.hasSelection()) {
                        SelectionRegion createdSelection = selectionTool.getSelection();
                        if (onSelectionCreatedCallback != null) {
                            onSelectionCreatedCallback.accept(createdSelection);
                        }
                        selectionTool.clearSelection();
                    }
                }
                // Move tool: Do NOT auto-execute on mouse up
                // The pending command remains as a preview-only operation until the user
                // explicitly commits with Enter key (handled in TextureCreatorImGui) or
                // cancels with ESC key. This allows multiple drag adjustments before committing.
                // Auto-executing on every mouse up would create multiple holes at intermediate
                // positions, which is incorrect behavior.
                // Note: Paste now uses move tool, so no separate paste command handling needed
                else {
                    // Execute the command if it has changes (non-color-picker/selection tools)
                    if (currentDrawCommand != null && currentDrawCommand.hasChanges() && commandHistory != null) {
                        commandHistory.executeCommand(currentDrawCommand);

                        // Notify that a color was used on the canvas
                        if (onColorUsedCallback != null) {
                            onColorUsedCallback.accept(currentColor);
                        }
                    }
                }
                currentDrawCommand = null;

                // Notify that drawing occurred
                if (onDrawCallback != null) {
                    onDrawCallback.run();
                }
            }

            // Update mouse state
            wasMouseDown = strokeButtonDown;
            if (!strokeButtonDown) {
                strokeActive = false;
            }
        }
    }

    /** Preview and accept: {@code NoiseFilterPanel}. */
    static final class Noise {
        int selectedAlgorithm = 0; // 0=Simplex, 1=Value, 2=White
        float strength = 0.5f;
        boolean gradient = false;
        final float scale = 1.0f;
        long noiseSeed;
        float blur = 0.3f;
        int octaves = 4;
        float spread = 0.5f;
        float edgeSoftness = 0.2f;
        Map<Integer, Integer> originalPixels = null; // Backup of original pixels
        SelectionRegion activeSelection = null;

        private boolean previewActive = false;
        private Layer activeLayer = null;
        private final Supplier<LayerManager> layerManagers;
        private final Supplier<CommandHistory> histories;

        Noise(Supplier<LayerManager> layerManagers, Supplier<CommandHistory> histories) {
            this.layerManagers = layerManagers;
            this.histories = histories;
        }

        void startPreview() {
            LayerManager layerManager = layerManagers.get();
            if (layerManager == null) return;

            activeLayer = layerManager.getActiveLayer();
            if (activeLayer == null) return;

            // Backup original pixels
            PixelCanvas canvas = activeLayer.getCanvas();
            originalPixels = new HashMap<>();
            int width = canvas.getWidth();
            int height = canvas.getHeight();

            for (int y = 0; y < height; y++) {
                for (int x = 0; x < width; x++) {
                    if (activeSelection == null || activeSelection.contains(x, y)) {
                        int key = y * width + x;
                        originalPixels.put(key, canvas.getPixel(x, y));
                    }
                }
            }

            previewActive = true;
            updatePreview();
        }

        private void updatePreview() {
            if (!previewActive || activeLayer == null || originalPixels == null) return;

            PixelCanvas canvas = activeLayer.getCanvas();
            int width = canvas.getWidth();

            // First restore original pixels
            for (Map.Entry<Integer, Integer> entry : originalPixels.entrySet()) {
                int key = entry.getKey();
                int x = key % width;
                int y = key / width;
                canvas.setPixel(x, y, entry.getValue());
            }

            // Then apply noise to canvas in real-time
            NoiseGenerator generator = createGenerator();
            NoiseConfig config = new NoiseConfig(generator, strength, gradient, scale,
                    blur, octaves, spread, edgeSoftness);
            NoiseFilter filter = new NoiseFilter(config);

            filter.apply(canvas, activeSelection);

            // Mark composite dirty
            LayerManager currentLayerManager = layerManagers.get();
            if (currentLayerManager != null) {
                currentLayerManager.markCompositeDirty();
            }
        }

        void acceptNoise() {
            CommandHistory commandHistory = histories.get();
            if (!previewActive || activeLayer == null || commandHistory == null) return;

            // Create command for undo/redo
            PixelCanvas canvas = activeLayer.getCanvas();
            DrawCommand command = new DrawCommand(canvas, "Apply Noise");

            int width = canvas.getWidth();

            // Record changes
            for (Map.Entry<Integer, Integer> entry : originalPixels.entrySet()) {
                int key = entry.getKey();
                int x = key % width;
                int y = key / width;
                int oldColor = entry.getValue();
                int newColor = canvas.getPixel(x, y);
                command.recordPixelChange(x, y, oldColor, newColor);
            }

            // Add to command history
            commandHistory.executeCommand(command);

            // Clean up preview state
            previewActive = false;
            originalPixels = null;
            activeLayer = null;
        }

        private NoiseGenerator createGenerator() {
            switch (selectedAlgorithm) {
                case 0:
                    return new SimplexNoiseGenerator(noiseSeed);
                case 1:
                    return new ValueNoiseGenerator(noiseSeed);
                case 2:
                    return new WhiteNoiseGenerator(noiseSeed);
                default:
                    return new SimplexNoiseGenerator(noiseSeed);
            }
        }
    }

    /** The colour, kept as hue, saturation and value: {@code ColorSelectionState}. */
    static final class Colour {
        private float hue, saturation, value;
        private int alpha;

        Colour() {
            setColor(0xFF000000); // opaque black
        }

        int getCurrentColor() {
            return ColorUtils.hsvToPackedColor(hue, saturation, value, alpha);
        }

        void setColor(int packedRgba) {
            float[] hsva = ColorUtils.packedColorToHsv(packedRgba);
            this.hue = hsva[0];
            this.saturation = hsva[1];
            this.value = hsva[2];
            this.alpha = (int) hsva[3];
        }
    }
}
