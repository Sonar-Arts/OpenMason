package com.openmason.main.systems.menus.panes.propertyPane.sections;

import com.openmason.main.systems.menus.dialogs.FileDialogService;
import com.openmason.main.systems.menus.panes.propertyPane.interfaces.IPanelSection;
import com.openmason.main.systems.menus.panes.propertyPane.interfaces.IViewportConnector;
import com.openmason.main.systems.menus.textureCreator.FaceTextures;
import com.openmason.engine.modeling.uv.FaceTextureManager;
import com.openmason.engine.modeling.uv.FaceTextureMapping;
import com.openmason.engine.modeling.uv.MaterialDefinition;
import com.openmason.main.systems.rendering.model.miscComponents.OMTTextureLoader;
import com.openmason.main.systems.rendering.model.miscComponents.TextureLoadResult;
import com.openmason.main.systems.menus.panes.propertyPane.inspector.InspectorRow;
import com.openmason.main.systems.viewport.state.FaceSelectionState;
import imgui.ImGui;
import imgui.type.ImBoolean;
import imgui.type.ImInt;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.nio.file.Path;
import java.nio.file.Paths;
import java.util.Set;

/**
 * Property panel section for per-face material assignment.
 * Visible only in Face edit mode. Allows assigning OMT textures as materials
 * to individually selected faces in the viewport. Painting a face is the C++ editor's (#208).
 *
 * <p>Integrates with:
 * <ul>
 *   <li>{@link FaceTextureManager} — material registration and face mapping</li>
 *   <li>{@link FaceSelectionState} — current face selection in the viewport</li>
 *   <li>{@link OMTTextureLoader} — loading OMT files as OpenGL textures</li>
 * </ul>
 */
public class FaceMaterialSection implements IPanelSection {

    private static final Logger logger = LoggerFactory.getLogger(FaceMaterialSection.class);

    private static final int DEFAULT_MATERIAL_ID = MaterialDefinition.DEFAULT.materialId();

    private final FileDialogService fileDialogService;
    private final OMTTextureLoader omtTextureLoader;
    private IViewportConnector viewportConnector;

    /**
     * Creates a new FaceMaterialSection.
     *
     * @param fileDialogService service for showing native file dialogs
     */
    public FaceMaterialSection(FileDialogService fileDialogService) {
        this.fileDialogService = fileDialogService;
        this.omtTextureLoader = new OMTTextureLoader();
    }

    /**
     * Set the viewport connector for accessing face selection and material state.
     *
     * @param connector the viewport connector
     */
    public void setViewportConnector(IViewportConnector connector) {
        this.viewportConnector = connector;
    }

    @Override
    public void render() {
        if (!isVisible()) {
            return;
        }

        FaceSelectionState selectionState = viewportConnector.getFaceSelectionState();

        if (selectionState == null || !selectionState.hasSelection()) {
            ImGui.textDisabled("No face selected");
            ImGui.spacing();
            return;
        }

        int selectionCount = selectionState.getSelectionCount();
        Set<Integer> selectedFaces = selectionState.getSelectedFaceIndices();

        // Selection row: label | face id(s)
        InspectorRow.label("Selection");
        if (selectionCount == 1) {
            int faceId = selectedFaces.iterator().next();
            ImGui.text("Face " + faceId);
        } else {
            ImGui.text(selectionCount + " faces");
        }

        // Material row: label | current material name (first selected face)
        int firstFaceId = selectedFaces.iterator().next();
        String materialName = getMaterialName(firstFaceId);
        InspectorRow.label("Material");
        ImGui.textDisabled(materialName);

        // Render layer selector (only for non-default materials)
        if (!materialName.equals("Default")) {
            renderRenderLayerSelector(firstFaceId);
            renderAutoResizeCheckbox(selectedFaces);
        }

        ImGui.spacing();

        // Assign OMT button
        if (ImGui.button("Assign OMT Texture...")) {
            handleAssignOMT(selectedFaces);
        }
        if (ImGui.isItemHovered()) {
            ImGui.setTooltip("Select an .OMT file to assign as material to the selected face(s)");
        }

        // Clear button (only show if non-default material is assigned)
        if (!materialName.equals("Default")) {
            ImGui.sameLine();
            if (ImGui.smallButton("Clear")) {
                handleClearMaterial(selectedFaces);
            }
            if (ImGui.isItemHovered()) {
                ImGui.setTooltip("Revert to default material");
            }
        }

        ImGui.spacing();
    }

    @Override
    public boolean isVisible() {
        return viewportConnector != null
                && viewportConnector.isConnected()
                && viewportConnector.isInFaceEditMode();
    }

    @Override
    public String getSectionName() {
        return "Face Material";
    }

    private static final String[] RENDER_LAYER_NAMES = {"Opaque", "Cutout", "Translucent"};
    private static final MaterialDefinition.RenderLayer[] RENDER_LAYER_VALUES =
            MaterialDefinition.RenderLayer.values();

    /**
     * Render a combo box to change the render layer of the material assigned to a face.
     * Changing to CUTOUT or TRANSLUCENT preserves transparent pixels; OPAQUE triggers
     * flood-fill on next edit to fill transparent regions.
     *
     * @param faceId face whose material render layer to change
     */
    private void renderRenderLayerSelector(int faceId) {
        FaceTextureManager ftm = viewportConnector.getFaceTextureManager();
        if (ftm == null) return;
        FaceTextureMapping mapping = ftm.getFaceMapping(faceId);
        if (mapping == null) return;
        MaterialDefinition material = ftm.getMaterial(mapping.materialId());
        if (material == null) return;

        int currentIdx = material.renderLayer().ordinal();
        ImInt selected = new ImInt(currentIdx);
        InspectorRow.label("Render Layer");
        ImGui.setNextItemWidth(-1);
        if (ImGui.combo("##faceRenderLayer", selected, RENDER_LAYER_NAMES)) {
            int newIdx = selected.get();
            if (newIdx != currentIdx && newIdx >= 0 && newIdx < RENDER_LAYER_VALUES.length) {
                MaterialDefinition updated = new MaterialDefinition(
                        material.materialId(), material.name(), material.textureId(),
                        RENDER_LAYER_VALUES[newIdx], material.properties());
                ftm.registerMaterial(updated);
                logger.info("Changed render layer for face {} material to {}",
                        faceId, RENDER_LAYER_VALUES[newIdx]);
            }
        }
        if (ImGui.isItemHovered()) {
            ImGui.setTooltip("Opaque: no transparency\nCutout: binary transparency (alpha test)\nTranslucent: full alpha blending");
        }
    }

    /**
     * Render an Auto-resize checkbox that lets the user toggle whether the
     * editor may rescale a face's texture when its geometry changes.
     *
     * <p>Reflects the {@code autoResize} flag of the first selected face's
     * mapping. Toggling applies the new value to every selected face that has
     * a mapping, so multi-selection edits stay coherent.
     *
     * @param selectedFaces faces whose mappings should receive the toggle
     */
    private void renderAutoResizeCheckbox(Set<Integer> selectedFaces) {
        FaceTextureManager ftm = viewportConnector.getFaceTextureManager();
        if (ftm == null || selectedFaces.isEmpty()) return;

        int firstFaceId = selectedFaces.iterator().next();
        FaceTextureMapping firstMapping = ftm.getFaceMapping(firstFaceId);
        if (firstMapping == null) return;

        ImBoolean state = new ImBoolean(firstMapping.autoResize());
        InspectorRow.label("Auto-resize");
        if (ImGui.checkbox("##faceAutoResize", state)) {
            boolean newValue = state.get();
            for (int faceId : selectedFaces) {
                FaceTextureMapping mapping = ftm.getFaceMapping(faceId);
                if (mapping != null && mapping.autoResize() != newValue) {
                    ftm.setFaceMapping(mapping.withAutoResize(newValue));
                }
            }
            logger.info("Set auto-resize to {} for {} face(s)", newValue, selectedFaces.size());
        }
        if (ImGui.isItemHovered()) {
            ImGui.setTooltip("When enabled, the editor rescales this face's texture\n"
                    + "to match geometry-derived dimensions on the next edit.\n"
                    + "Disable to preserve a manually chosen texture size.");
        }
    }

    /**
     * Get the display name of the material assigned to a face.
     *
     * @param faceId face identifier
     * @return material name, or "Default" if no mapping exists
     */
    private String getMaterialName(int faceId) {
        FaceTextureManager ftm = viewportConnector.getFaceTextureManager();
        if (ftm == null) {
            return "Default";
        }

        FaceTextureMapping mapping = ftm.getFaceMapping(faceId);
        if (mapping == null) {
            return "Default";
        }

        MaterialDefinition material = ftm.getMaterial(mapping.materialId());
        if (material == null) {
            return "Default";
        }

        return material.name();
    }

    /**
     * Handle OMT texture assignment through file dialog.
     *
     * @param selectedFaces set of selected face IDs
     */
    private void handleAssignOMT(Set<Integer> selectedFaces) {
        fileDialogService.showOpenOMTDialog(filePath -> {
            Path omtPath = Paths.get(filePath);
            String fileName = omtPath.getFileName().toString();

            TextureLoadResult result = omtTextureLoader.loadTextureComposite(omtPath);
            if (!result.isSuccess()) {
                logger.error("Failed to load OMT texture: {}", filePath);
                return;
            }

            FaceTextureManager ftm = viewportConnector.getFaceTextureManager();
            if (ftm == null) {
                logger.error("FaceTextureManager not available");
                return;
            }

            // Create and register a new material
            int materialId = FaceTextures.allocateNextMaterialId();
            MaterialDefinition material = new MaterialDefinition(
                    materialId,
                    fileName,
                    result.getTextureId(),
                    MaterialDefinition.RenderLayer.OPAQUE,
                    MaterialDefinition.MaterialProperties.NONE
            );
            ftm.registerMaterial(material);

            // Assign material to all selected faces
            for (int faceId : selectedFaces) {
                viewportConnector.setFaceTexture(faceId, materialId);
            }

            logger.info("Assigned OMT material '{}' (ID {}) to {} face(s)",
                    fileName, materialId, selectedFaces.size());
        });
    }

    /**
     * Clear material assignment on selected faces (revert to default).
     *
     * @param selectedFaces set of selected face IDs
     */
    private void handleClearMaterial(Set<Integer> selectedFaces) {
        for (int faceId : selectedFaces) {
            viewportConnector.setFaceTexture(faceId, DEFAULT_MATERIAL_ID);
        }
        logger.info("Cleared material on {} face(s)", selectedFaces.size());
    }

}
