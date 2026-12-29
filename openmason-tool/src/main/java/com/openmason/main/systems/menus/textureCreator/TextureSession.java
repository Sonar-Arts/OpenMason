package com.openmason.main.systems.menus.textureCreator;

import com.openmason.engine.modeling.EditableModel;
import com.openmason.main.systems.menus.panes.propertyPane.interfaces.IViewportConnector;
import com.openmason.main.systems.menus.preferences.PreferencesManager;
import com.openmason.main.systems.menus.textureCreator.coordinators.PasteCoordinator;
import com.openmason.main.systems.menus.textureCreator.coordinators.ToolCoordinator;
import com.openmason.main.systems.menus.textureCreator.palette.PaletteLibrary;
import com.openmason.main.systems.menus.textureCreator.palette.PalettePersistence;
import com.openmason.main.systems.menus.textureCreator.tools.DrawingTool;
import com.openmason.main.systems.menus.textureCreator.tools.EraserTool;
import com.openmason.main.systems.menus.textureCreator.tools.PencilTool;
import com.openmason.main.systems.menus.textureCreator.tools.ToolSet;

import java.util.List;
import java.util.function.Supplier;

/**
 * The open textures without a window: their documents, the chosen tool and colour, the saved palettes, and the live preview
 * of a painted face on the model. The {@code tex_*} and {@code canvas_*} tools and the scripts work on it (until OpenMason
 * #9); the Texture Editor itself is the C++ editor's (#208).
 */
public final class TextureSession {

    private final TextureCreatorState state = new TextureCreatorState();
    private final TextureCreatorController controller = new TextureCreatorController(state);
    private final ToolSet toolSet = new ToolSet();
    private final ToolCoordinator toolCoordinator = new ToolCoordinator(state, toolSet);
    private final PaletteLibrary palettes;
    private final TexturePreviewPipeline preview;
    private final FaceTextures faces;
    private boolean open;

    /**
     * @param model    shows the faces that are painted
     * @param viewport the model's viewport, or null while there is none
     */
    public TextureSession(PreferencesManager preferencesManager, EditableModel model, Supplier<IViewportConnector> viewport) {
        TextureCreatorPreferences preferences = new TextureCreatorPreferences(preferencesManager);

        // Every change of the palettes is saved at once.
        PalettePersistence persistence = new PalettePersistence(preferencesManager);
        palettes = persistence.load();
        palettes.setChangeListener(() -> persistence.save(palettes));
        palettes.getActiveModel().setChangeListener(() -> persistence.save(palettes));

        toolCoordinator.setDependencies(controller, new PasteCoordinator(state, controller, toolCoordinator, preferences));
        toolSet.setSelectionManager(state.getSelectionManager());
        toolSet.setPreferences(preferences);
        state.setCurrentTool(toolSet.getCurrentTool());
        for (DrawingTool tool : toolSet.getTools()) {
            if (tool instanceof PencilTool pencil) {
                pencil.setSymmetryState(state.getSymmetryState());
            } else if (tool instanceof EraserTool eraser) {
                eraser.setSymmetryState(state.getSymmetryState());
            }
        }

        // A pending move or paste settles into its own document before a switch; the tools follow the active one's selection.
        controller.setBeforeDocumentSwitch(toolCoordinator::settlePendingTransform);
        controller.addDocumentListener(new TextureCreatorController.DocumentListener() {
            @Override
            public void activated(TextureDocument document) {
                toolSet.setSelectionManager(document.getSelectionManager());
            }
        });

        preview = new TexturePreviewPipeline(controller, model);
        faces = new FaceTextures(viewport, controller);
    }

    public TextureCreatorController getController() { return controller; }
    public TextureCreatorState getState() { return state; }
    public PaletteLibrary getPaletteLibrary() { return palettes; }
    public FaceTextures getFaces() { return faces; }

    /** Names of every tool, in the order of the strip (e.g. "Pencil", "Eraser"). */
    public List<String> getToolNames() {
        return toolSet.getTools().stream().map(DrawingTool::getName).toList();
    }

    /** Name of the chosen tool. */
    public String getCurrentToolName() {
        return state.getCurrentTool().getName();
    }

    /** Chooses a tool by its name, whatever the case; false when there is none of that name. */
    public boolean selectToolByName(String name) {
        if (name == null) return false;
        for (DrawingTool tool : toolSet.getTools()) {
            if (tool.getName().equalsIgnoreCase(name.trim())) {
                toolCoordinator.switchToTool(tool);
                return true;
            }
        }
        return false;
    }

    /** What {@code tex_editor_status} tells: whether a tool opened a texture since the project hub was left. */
    public boolean isOpen() { return open; }
    public void setOpen(boolean open) { this.open = open; }

    /** Pushes the active face document's pending edits to its GPU texture; once a frame, and when a tool needs them there. */
    public void flushPreview() {
        preview.flush();
    }

    public void dispose() {
        preview.dispose();
    }
}
