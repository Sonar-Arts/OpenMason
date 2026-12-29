package com.openmason.main.systems.menus.textureCreator;

import com.openmason.engine.modeling.uv.FaceTextureManager;
import com.openmason.engine.modeling.uv.FaceTextureMapping;
import com.openmason.engine.modeling.uv.FaceTextureSizer;
import com.openmason.engine.modeling.uv.MaterialDefinition;
import com.openmason.main.systems.menus.panes.propertyPane.interfaces.IViewportConnector;
import com.openmason.main.systems.menus.textureCreator.canvas.PixelCanvas;
import com.openmason.main.systems.rendering.model.miscComponents.OMTTextureLoader;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.util.Objects;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.function.Supplier;

/**
 * Opens a face of the model for painting and resizes its texture, for the {@code tex_*} tools ({@code tex_open_editor},
 * {@code tex_resize_face_texture}). For the user both are the C++ editor's (#208).
 */
public final class FaceTextures {

    private static final Logger logger = LoggerFactory.getLogger(FaceTextures.class);

    private static final int BLANK_FACE_TEXTURE_SIZE = 16;
    private static final int BLANK_FACE_FILL_COLOR = PixelCanvas.packRGBA(0xCC, 0xCC, 0xCC, 0xFF);
    private static final int RESIZE_MIN = 1;
    private static final int RESIZE_MAX = 1024;

    /** Counter for generating unique material IDs. Starts at 1 since 0 is the default material. */
    private static final AtomicInteger nextMaterialId = new AtomicInteger(1);

    private final Supplier<IViewportConnector> viewport;
    private final FaceEditorBridge bridge;
    private final OMTTextureLoader omtTextureLoader = new OMTTextureLoader();

    /** @param viewport the model's viewport, or null while there is none */
    FaceTextures(Supplier<IViewportConnector> viewport, TextureCreatorController controller) {
        this.viewport = Objects.requireNonNull(viewport, "viewport");
        this.bridge = new FaceEditorBridge(controller);
    }

    private IViewportConnector viewport() {
        return viewport.get();
    }

    private FaceTextureManager faceTextures() {
        IViewportConnector connector = viewport();
        return connector != null ? connector.getFaceTextureManager() : null;
    }

    /**
     * Synchronize the material ID counter after loading a file with existing materials.
     * Bumps the counter to at least {@code loadedMaxId + 1} so that new materials
     * created by the user will not collide with loaded material IDs.
     *
     * @param loadedMaxId the highest material ID found in the loaded data
     */
    public static void syncNextMaterialId(int loadedMaxId) {
        nextMaterialId.updateAndGet(current -> Math.max(current, loadedMaxId + 1));
    }

    /**
     * Allocate and return the next unique material ID.
     * Thread-safe — uses the shared atomic counter.
     *
     * @return A new unique material ID
     */
    public static int allocateNextMaterialId() {
        return nextMaterialId.getAndIncrement();
    }

    /**
     * Opens {@code faceId} for painting: finds or creates the face's material, loads its pixels into the canvas and opens
     * the face's document. Must run on the GL thread.
     *
     * @return true if the face was opened
     */
    public boolean open(int faceId) {
        if (viewport() == null) {
            return false;
        }
        String materialName = getMaterialName(faceId);
        boolean opened;

        FaceTextureManager ftm = viewport().getFaceTextureManager();
        if (ftm == null) {
            logger.error("FaceTextureManager not available");
            return false;
        }

        // Already open as a document tab for its current material: just bring that tab forward
        // (re-reading the GPU pixels would flatten its layers and drop its undo history).
        FaceTextureMapping current = ftm.getFaceMapping(faceId);
        if (current != null && bridge.focusOpenFaceDocument(faceId, current.materialId())) {
            viewport().setEditingFaceIndex(faceId);
            return true;
        }

        if (materialName.equals("Default")) {
            // Compute texture dimensions from face geometry (falls back to default if unavailable)
            int[] faceDims = viewport().computeFaceTextureDimensions(
                    faceId, FaceTextureSizer.DEFAULT_PIXELS_PER_UNIT);
            if (faceDims == null) {
                logger.debug("No face geometry data for face {} — using default {}x{} canvas",
                        faceId, BLANK_FACE_TEXTURE_SIZE, BLANK_FACE_TEXTURE_SIZE);
            }
            int texW = (faceDims != null) ? faceDims[0] : BLANK_FACE_TEXTURE_SIZE;
            int texH = (faceDims != null) ? faceDims[1] : BLANK_FACE_TEXTURE_SIZE;

            // Create a GPU texture for this face (gray, matches default appearance)
            int gpuTextureId = omtTextureLoader.createBlankTexture(texW, texH);
            if (gpuTextureId <= 0) {
                logger.error("Failed to create blank GPU texture for face {}", faceId);
                return false;
            }

            // Register as a new material and assign to the face
            int materialId = nextMaterialId.getAndIncrement();
            MaterialDefinition material = new MaterialDefinition(
                    materialId, "Face " + faceId, gpuTextureId,
                    MaterialDefinition.RenderLayer.OPAQUE,
                    MaterialDefinition.MaterialProperties.NONE);
            ftm.registerMaterial(material);
            viewport().setFaceTexture(faceId, materialId);

            // Create a matching canvas so the preview pipeline
            // uploads correct data (canvas dimensions must match the GPU texture)
            bridge.prepareBlankCanvas(texW, texH, BLANK_FACE_FILL_COLOR);

            // Compute polygon AFTER setFaceTexture, which triggers UV regeneration.
            // Before material assignment the face has no mapping, so this falls back
            // to 3D projection — but computing after ensures consistency.
            float[][] polygon2D = viewport().computeFacePolygon2D(faceId);
            opened = openWithPolygonMask(ftm, faceId, polygon2D);
        } else {
            // Existing material: if shared with other faces, clone into a per-face
            // copy so edits are isolated. Then check if geometry changed and resize.
            FaceTextureMapping mapping = ftm.getFaceMapping(faceId);
            if (mapping != null) {
                MaterialDefinition material = ftm.getMaterial(mapping.materialId());
                if (material != null && material.textureId() > 0) {

                    // Safety: clone if this material is used by more than one face
                    material = ensurePerFaceMaterial(ftm, faceId, material);

                    int[] existingDims = viewport().getTextureDimensions(material.textureId());
                    int[] currentDims = viewport().computeFaceTextureDimensions(
                            faceId, FaceTextureSizer.DEFAULT_PIXELS_PER_UNIT);

                    boolean dimensionsChanged = existingDims != null && currentDims != null
                            && (existingDims[0] != currentDims[0] || existingDims[1] != currentDims[1]);

                    // Honor per-face autoResize opt-out: MCP tools that explicitly sized
                    // the texture set autoResize=false so the user's chosen dimensions
                    // survive geometry edits.
                    if (dimensionsChanged && !mapping.autoResize()) {
                        logger.debug("Skipping auto-resize for face {} (autoResize=false): geometry suggests {}x{}, keeping {}x{}",
                                faceId, currentDims[0], currentDims[1], existingDims[0], existingDims[1]);
                        dimensionsChanged = false;
                    }

                    if (dimensionsChanged) {
                        // Face geometry changed — rescale existing painted pixels
                        // into the new dimensions using PixelCanvas.resized() so the
                        // rescaling is consistent with the editor's own resize.
                        byte[] oldPixels = viewport().readTexturePixels(material.textureId());
                        PixelCanvas oldCanvas = new PixelCanvas(existingDims[0], existingDims[1]);
                        if (oldPixels != null) {
                            int[] px = oldCanvas.getPixels();
                            int count = Math.min(px.length, oldPixels.length / 4);
                            for (int i = 0; i < count; i++) {
                                int off = i * 4;
                                px[i] = PixelCanvas.packRGBA(
                                        oldPixels[off] & 0xFF, oldPixels[off + 1] & 0xFF,
                                        oldPixels[off + 2] & 0xFF, oldPixels[off + 3] & 0xFF);
                            }
                        }
                        PixelCanvas resizedCanvas = oldCanvas.resized(currentDims[0], currentDims[1]);

                        int newGpuTexId = omtTextureLoader.uploadPixelCanvasToGPU(resizedCanvas);
                        if (newGpuTexId > 0) {
                            MaterialDefinition updatedMaterial = new MaterialDefinition(
                                    material.materialId(), material.name(), newGpuTexId,
                                    material.renderLayer(), material.properties());
                            ftm.registerMaterial(updatedMaterial);
                            // Re-assign to trigger UV regeneration with new dimensions
                            viewport().setFaceTexture(faceId, material.materialId());

                            byte[] resizedBytes = resizedCanvas.getPixelsAsRGBABytes();
                            bridge.prepareCanvasFromPixels(
                                    currentDims[0], currentDims[1], resizedBytes);
                            logger.info("Resized face {} texture from {}x{} to {}x{} after geometry change",
                                    faceId, existingDims[0], existingDims[1],
                                    currentDims[0], currentDims[1]);
                        }
                    } else {
                        // Same dimensions — just load existing pixels into the
                        // editor canvas without flood-fill or UV regeneration.
                        // This preserves intentional transparency (erased pixels).
                        int[] dims = (existingDims != null) ? existingDims : currentDims;
                        byte[] pixels = viewport().readTexturePixels(material.textureId());
                        if (dims != null && pixels != null) {
                            bridge.prepareCanvasFromPixels(dims[0], dims[1], pixels);
                        }
                    }
                }
            }
            // Compute polygon AFTER any UV regeneration so the mask reflects
            // the current geometry (vertex moves change UVs on next regen).
            float[][] polygon2D = viewport().computeFacePolygon2D(faceId);
            opened = openWithPolygonMask(ftm, faceId, polygon2D);
        }

        if (opened) {
            // Switch from filled overlay to outline so the real-time texture preview is visible
            viewport().setEditingFaceIndex(faceId);
        }
        return opened;
    }

    /**
     * Open a face for editing using polygon mask when 2D geometry is available,
     * falling back to rectangular mode when it is not.
     *
     * @param ftm       face texture manager
     * @param faceId    face to open
     * @param polygon2D projected 2D polygon (nullable)
     * @return true if the face was opened successfully
     */
    private boolean openWithPolygonMask(FaceTextureManager ftm, int faceId, float[][] polygon2D) {
        if (polygon2D != null) {
            return bridge.openFaceForEditing(
                    ftm, faceId, polygon2D[0], polygon2D[1], 800, 600);
        }
        return bridge.openRectFaceForEditing(ftm, faceId, 800, 600);
    }

    /**
     * Get the display name of the material assigned to a face.
     *
     * @param faceId face identifier
     * @return material name, or "Default" if no mapping exists
     */
    private String getMaterialName(int faceId) {
        FaceTextureManager ftm = viewport().getFaceTextureManager();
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
     * If the material is shared by multiple faces, clone its GPU texture into a
     * new per-face material assigned only to {@code faceId}. Returns the
     * (possibly new) material that is exclusive to this face.
     */
    private MaterialDefinition ensurePerFaceMaterial(FaceTextureManager ftm, int faceId,
                                                      MaterialDefinition material) {
        // Count faces that share this material
        int usageCount = 0;
        for (FaceTextureMapping m : ftm.getAllMappings()) {
            if (m.materialId() == material.materialId()) {
                usageCount++;
                if (usageCount > 1) break;
            }
        }
        if (usageCount <= 1) {
            return material; // Already exclusive
        }

        // Clone GPU texture
        int[] dims = viewport().getTextureDimensions(material.textureId());
        byte[] pixels = viewport().readTexturePixels(material.textureId());
        if (dims == null || pixels == null) {
            logger.warn("Cannot clone shared material {} — texture read failed", material.materialId());
            return material;
        }

        PixelCanvas canvas = new PixelCanvas(dims[0], dims[1]);
        int[] px = canvas.getPixels();
        int count = Math.min(px.length, pixels.length / 4);
        for (int i = 0; i < count; i++) {
            int off = i * 4;
            px[i] = PixelCanvas.packRGBA(
                    pixels[off] & 0xFF, pixels[off + 1] & 0xFF,
                    pixels[off + 2] & 0xFF, pixels[off + 3] & 0xFF);
        }
        int clonedTexId = omtTextureLoader.uploadPixelCanvasToGPU(canvas);
        if (clonedTexId <= 0) {
            logger.warn("Cannot clone shared material {} — GPU upload failed", material.materialId());
            return material;
        }

        int newMaterialId = nextMaterialId.getAndIncrement();
        MaterialDefinition cloned = new MaterialDefinition(
                newMaterialId, "Face " + faceId, clonedTexId,
                material.renderLayer(), material.properties());
        ftm.registerMaterial(cloned);
        viewport().setFaceTexture(faceId, newMaterialId);

        logger.info("Cloned shared material {} → {} for face {}", material.materialId(), newMaterialId, faceId);
        return cloned;
    }

    /** True if a face is the active document and its texture can be resized. */
    public boolean canResize() {
        return bridge.isFaceRegionActive() && bridge.getActiveFaceRegionMaterialId() > 0;
    }

    /**
     * Resizes the texture of the face that is the active document: its GPU texture is read back, rescaled nearest-neighbour
     * ({@link PixelCanvas#resized}), uploaded as a new one and shown in the document in place. UVs stay: the face's
     * {@code uvRegion} is normalized within the texture.
     *
     * @return true if the resize was applied
     */
    public boolean resizeCurrentFace(int newWidth, int newHeight) {
        if (!canResize()) {
            logger.warn("Cannot resize: no face region is active");
            return false;
        }
        FaceTextureManager ftm = faceTextures();
        if (ftm == null) {
            logger.warn("Cannot resize: FaceTextureManager is unavailable");
            return false;
        }
        int materialId = bridge.getActiveFaceRegionMaterialId();
        int faceId = findFaceForMaterial(ftm, materialId);
        if (faceId < 0) {
            logger.warn("Cannot resize: no face found for material {}", materialId);
            return false;
        }
        int w = Math.clamp(newWidth, RESIZE_MIN, RESIZE_MAX);
        int h = Math.clamp(newHeight, RESIZE_MIN, RESIZE_MAX);
        apply(faceId, materialId, w, h);
        return true;
    }

    private int findFaceForMaterial(FaceTextureManager ftm, int materialId) {
        for (FaceTextureMapping m : ftm.getAllMappings()) {
            if (m.materialId() == materialId) {
                return m.faceId();
            }
        }
        return -1;
    }

    private void apply(int faceId, int materialId, int newWidth, int newHeight) {
        FaceTextureManager ftm = faceTextures();
        if (ftm == null) {
            logger.error("FaceTextureManager not available — cannot apply resize");
            return;
        }
        MaterialDefinition material = ftm.getMaterial(materialId);
        if (material == null || material.textureId() <= 0) {
            logger.warn("Material {} unavailable — cannot apply resize", materialId);
            return;
        }

        int[] dims = viewport().getTextureDimensions(material.textureId());
        byte[] pixels = viewport().readTexturePixels(material.textureId());
        if (dims == null || pixels == null) {
            logger.error("Failed to read GPU texture for material {}", materialId);
            return;
        }
        if (dims[0] == newWidth && dims[1] == newHeight) {
            logger.debug("Texture already at {}x{} — skipping resize", newWidth, newHeight);
            return;
        }

        PixelCanvas oldCanvas = new PixelCanvas(dims[0], dims[1]);
        int[] px = oldCanvas.getPixels();
        int count = Math.min(px.length, pixels.length / 4);
        for (int i = 0; i < count; i++) {
            int off = i * 4;
            px[i] = PixelCanvas.packRGBA(
                    pixels[off] & 0xFF, pixels[off + 1] & 0xFF,
                    pixels[off + 2] & 0xFF, pixels[off + 3] & 0xFF);
        }

        PixelCanvas resized = oldCanvas.resized(newWidth, newHeight);
        int newTexId = omtTextureLoader.uploadPixelCanvasToGPU(resized);
        if (newTexId <= 0) {
            logger.error("Failed to upload resized texture for face {}", faceId);
            return;
        }

        MaterialDefinition updated = new MaterialDefinition(
                material.materialId(), material.name(), newTexId,
                material.renderLayer(), material.properties());
        ftm.registerMaterial(updated);
        viewport().setFaceTexture(faceId, material.materialId());

        logger.info("Resized face {} texture from {}x{} to {}x{}",
                faceId, dims[0], dims[1], newWidth, newHeight);

        // Refresh editor canvas in place + re-open the face region so the polygon
        // mask and view framing reflect the new canvas dimensions.
        byte[] resizedBytes = resized.getPixelsAsRGBABytes();
        bridge.prepareCanvasFromPixels(newWidth, newHeight, resizedBytes);

        float[][] polygon2D = viewport().computeFacePolygon2D(faceId);
        if (polygon2D != null) {
            bridge.openFaceForEditing(ftm, faceId, polygon2D[0], polygon2D[1], 800, 600);
        } else {
            bridge.openRectFaceForEditing(ftm, faceId, 800, 600);
        }
    }
}
