package com.openmason.main.systems.menus.textureCreator.tools;

import com.openmason.main.systems.menus.textureCreator.TextureCreatorPreferences;
import com.openmason.main.systems.menus.textureCreator.selection.SelectionManager;
import com.openmason.main.systems.menus.textureCreator.tools.grabber.GrabberTool;
import com.openmason.main.systems.menus.textureCreator.tools.move.MoveToolController;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.util.List;

/**
 * The texture tools in the order of the tool strip, and which one is chosen. The strip itself is the C++ editor's (#208).
 */
public final class ToolSet {

    private static final Logger logger = LoggerFactory.getLogger(ToolSet.class);

    private final MoveToolController moveTool = new MoveToolController();
    private final ShapeTool shapeTool = new ShapeTool();
    private final SelectionBrushTool selectionBrushTool = new SelectionBrushTool();
    private final List<DrawingTool> tools = List.of(new GrabberTool(), moveTool, new PencilTool(), new EraserTool(), new FillTool(),
            new ColorPickerTool(), new LineTool(), shapeTool, new RectangleSelectionTool(), selectionBrushTool);
    private DrawingTool currentTool = tools.getFirst(); // Grabber

    /** The move tool and the selection brush work on this selection. */
    public void setSelectionManager(SelectionManager selectionManager) {
        moveTool.setSelectionManager(selectionManager);
        selectionBrushTool.setSelectionManager(selectionManager);
    }

    /** What the move and shape tools ask the user's settings for. */
    public void setPreferences(TextureCreatorPreferences preferences) {
        moveTool.setPreferences(preferences);
        shapeTool.setPreferences(preferences);
    }

    public void setCurrentTool(DrawingTool tool) {
        currentTool.reset();
        currentTool = tool;
        logger.debug("Tool changed to: {}", tool.getName());
    }

    public DrawingTool getCurrentTool() {
        return currentTool;
    }

    public List<DrawingTool> getTools() {
        return tools;
    }

    public MoveToolController getMoveToolInstance() {
        return moveTool;
    }
}
