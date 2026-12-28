package com.openmason.engine.modeling;

import com.openmason.engine.diagnostics.GpuMemoryTracker;
import com.openmason.engine.format.omo.MaskPlan;
import com.openmason.engine.format.omo.OMOFormat;
import com.openmason.engine.modeling.core.EditCostStats;
import com.openmason.engine.modeling.core.MeshGpuState;
import com.openmason.engine.modeling.core.MeshRebuildPipeline;
import com.openmason.engine.modeling.core.NativeModel;
import com.openmason.engine.modeling.editable.EditableMeshSnapshot;
import com.openmason.engine.modeling.editable.MeshImporter;
import com.openmason.engine.modeling.editable.RenderMesh;
import com.openmason.engine.modeling.extraction.FaceExtractor;
import com.openmason.engine.modeling.notification.MeshChangeNotifier;
import com.openmason.engine.modeling.parts.MeshRange;
import com.openmason.engine.modeling.parts.ModelPartDescriptor;
import com.openmason.engine.modeling.parts.ModelPartManager;
import com.openmason.engine.modeling.parts.PartMeshRebuilder;
import com.openmason.engine.modeling.parts.PartPalette;
import com.openmason.engine.modeling.shading.ModelShading;
import com.openmason.engine.modeling.topology.MeshTopology;
import com.openmason.engine.modeling.uv.FaceProjectionUtil;
import com.openmason.engine.modeling.uv.FaceTextureManager;
import com.openmason.engine.modeling.uv.FaceTextureMapping;
import com.openmason.engine.modeling.uv.MaterialDefinition;
import com.openmason.engine.modeling.uv.TextureGPUOperations;
import com.openmason.engine.rendering.model.draw.MaterialTextures;
import com.openmason.engine.rendering.model.draw.ModelAppearance;
import com.openmason.engine.rendering.model.draw.ModelDrawPlan;
import com.openmason.engine.rendering.model.draw.ModelGpuMesh;
import com.openmason.engine.rendering.model.draw.ModelLighting;
import com.openmason.engine.rendering.model.draw.ModelRenderer;
import com.openmason.engine.rig.JointPalette;
import com.openmason.engine.rig.PackedSkin;
import com.openmason.engine.rig.RigMorphs;
import org.joml.Matrix4f;
import org.joml.Vector3f;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.Map;

/**
 * The editable model: the mesh with its parts, per-face textures and topology, and every edit of them. All of that is one
 * native document ({@link NativeModel}); its views are {@link #getPartManager()}, {@link #getFaceTextureManager()} and the
 * mesh behind {@link MeshRebuildPipeline}, which keeps the Java copies of the derived mesh and says what an edit left stale.
 *
 * <p>It owns no draw code: {@link #render} hands its {@link ModelGpuMesh} and a material-sorted {@link ModelDrawPlan} to the
 * engine {@link ModelRenderer}, the path games draw models through. The GPU copy is synced at draw time. Everything but
 * drawing works without GL.
 */
public class EditableModel {

    private static final Logger logger = LoggerFactory.getLogger(EditableModel.class);

    private final NativeModel model = newDocument();
    private final MeshChangeNotifier changeNotifier = new MeshChangeNotifier();
    private final FaceTextureManager faceTextureManager = new FaceTextureManager(model);
    private final ModelPartManager partManager = new ModelPartManager(model);

    // When true, render() draws every face untextured in the lighting's base colour
    private boolean forceUnrendered = false;

    // GPU copy: created by initialize(), synced from gpuState at draw time
    private final MeshGpuState gpuState = new MeshGpuState();
    private final MeshRebuildPipeline rebuildPipeline = new MeshRebuildPipeline(model, changeNotifier, gpuState);

    // The model's texture (0 = none) and how a file says its UVs are laid out
    private int textureId;
    private UVMode uvMode = UVMode.FLAT;

    // Smooth shading (#169): one native store per part; corner normals derived per rebuild
    private final ModelShading shading;
    private boolean normalsUploaded;
    private short[] uploadedNormals;
    private ModelGpuMesh gpuMesh;
    private ModelDrawPlan drawPlan;
    private float[] uploadedUvs;
    private boolean initialized;

    // Scene-viewport preview of shape keys / vertex groups (#171 / #172, #175 INTEG): fed by the host's rigging data.
    private VertexDataPreviewSource vertexDataPreview;
    private final ModelAppearance appearance = new ModelAppearance();
    private RigMorphs cornerMorphs;          // on the GPU mesh, owned here
    private long morphsDataRevision = Long.MIN_VALUE;
    private RenderMesh morphsMesh;
    private long previewRevision = Long.MIN_VALUE;
    private MaskPlan maskPlan;         // over the uploaded index buffer, owned here
    private long maskDataRevision = Long.MIN_VALUE;
    private RenderMesh maskMesh;
    // Triangle order of the uploaded index buffer (slot -> render triangle), built on request.
    private int[] uploadedTriangleKeys;
    private int[] uploadedMaskPermutation;
    private int[] uploadedTriangleOrder;

    // Part / bone transforms as GPU matrices (#175 F2): a per-corner skin bound at each structural rebuild and
    // a palette filled every draw, so a gizmo drag or a preview pose costs a palette upload, not a re-bake.
    private final PartPalette partPalette = new PartPalette(model);
    private final JointPalette palette = new JointPalette();

    // Material ids.
    //
    // Per-instance, NOT static: ids only have to be unique within one model's
    // FaceTextureManager, and allocateMaterialId() already self-heals against this
    // renderer's own highest existing id. A shared counter meant that merely loading
    // other models (a scene full of them) inflated the ids the editor then wrote into
    // saved .omo files.
    private final java.util.concurrent.atomic.AtomicInteger materialIdCounter =
            new java.util.concurrent.atomic.AtomicInteger(100);

    public EditableModel() {
        partManager.setCombinedVertexResolver(rebuildPipeline::cornerToSoupIndices);
        shading = new ModelShading(model, this::partSpans);
        rebuildPipeline.setBakeHook(partManager::baked);
    }

    /** Another kind of document for the replay of recorded edits. Runs before anything else of this is made. */
    NativeModel newDocument() {
        return new NativeModel(false);
    }

    private float[] positions() {
        RenderMesh rm = rebuildPipeline.getLastRenderMesh();
        return rm != null ? rm.vertices() : null;
    }

    private float[] texCoords() {
        RenderMesh rm = rebuildPipeline.getLastRenderMesh();
        return rm != null ? rm.texCoords() : null;
    }

    private int[] indices() {
        RenderMesh rm = rebuildPipeline.getLastRenderMesh();
        return rm != null ? rm.indices() : null;
    }

    // =========================================================================
    // GPU LIFECYCLE + DRAWING (through the engine ModelRenderer)
    // =========================================================================

    /** Creates the GPU mesh. Must run on the GL thread; safe to call twice. */
    public void initialize() {
        if (initialized) return;
        gpuMesh = new ModelGpuMesh(true, GpuMemoryTracker.Category.OTHER);
        gpuState.markAll();
        uploadedSkinVersion = -1;
        normalsUploaded = false;
        rebuildPipeline.markDrawBatchesDirty();
        uploadedUvs = null;
        initialized = true;
    }

    /** True once {@link #initialize()} created the GPU mesh. */
    public boolean isInitialized() {
        return initialized;
    }

    /**
     * Releases the GPU mesh (GL thread) and the preview data. The model itself stays usable, also for another
     * {@link #initialize()}; its document goes with it.
     */
    public void cleanup() {
        if (gpuMesh != null) {
            gpuMesh.close();
            gpuMesh = null;
        }
        drawPlan = null;
        uploadedUvs = null;
        uploadedNormals = null;
        normalsUploaded = false;
        partPalette.invalidate();
        uploadedSkinVersion = -1;
        initialized = false;
        releasePreviewData();
    }

    private void releasePreviewData() {
        if (cornerMorphs != null) {
            cornerMorphs.close();
            cornerMorphs = null;
        }
        if (maskPlan != null) {
            maskPlan.close();
            maskPlan = null;
        }
        morphsDataRevision = Long.MIN_VALUE;
        maskDataRevision = Long.MIN_VALUE;
        previewRevision = Long.MIN_VALUE;
        morphsMesh = null;
        maskMesh = null;
        uploadedTriangleKeys = null;
        uploadedMaskPermutation = null;
        uploadedTriangleOrder = null;
    }

    /**
     * Draws the model through the engine {@link ModelRenderer} lit pass. Part transforms are baked into the
     * vertices at each structural rebuild; every corner is GPU-skinned by its part's palette slot
     * ({@link PartPalette}): {@code modelMatrix} while the part sits where it was
     * baked, {@code modelMatrix · W · B⁻¹} while a gizmo drag moves it, posed skin matrices while a preview pose
     * deforms a skinned part. Faces without a material texture use the model's texture, or the lighting's base
     * colour when there is none; in unrendered mode every face uses the base colour.
     */
    public void render(ModelRenderer renderer, Matrix4f modelMatrix, Matrix4f view,
                       Matrix4f projection, ModelLighting lighting) {
        if (!initialized || renderer == null || getTotalVertexCount() == 0) {
            return;
        }
        syncGpu();
        fillPalette(modelMatrix);
        renderer.drawLit(gpuMesh, drawPlan, forceUnrendered ? MaterialTextures.UNTEXTURED : batchTextures,
                palette, view, projection, lighting, null, previewAppearance());
    }

    private void fillPalette(Matrix4f modelMatrix) {
        partPalette.fill(partManager, modelMatrix, palette);
    }

    /**
     * GL-free: brings the per-corner skin up to date and fills the joint palette the next draw would use with
     * {@code modelMatrix} (tests, diagnostics). The returned palette is reused by the next call.
     */
    public JointPalette computePalette(Matrix4f modelMatrix) {
        // GL-free callers never clear the GPU dirty state: a new derivation (a new render mesh) is the signal.
        if (rebuildPipeline.getLastRenderMesh() != paletteMesh) {
            partPalette.invalidate();
        }
        refreshPartSkin();
        fillPalette(modelMatrix);
        return palette;
    }

    /** The GPU mesh (null before {@link #initialize()}): diagnostics and GL tests read its skin attributes back. */
    public ModelGpuMesh getGpuMesh() {
        return gpuMesh;
    }

    /** The per-corner skin the GPU draws with (null before the first sync / {@link #computePalette}). */
    public PackedSkin getCornerSkin() {
        return partPalette.packed();
    }

    /**
     * The corner positions as the GPU draws them with {@link #computePalette}'s palette (CPU twin of the vertex
     * shader's skinning; tests and diagnostics).
     */
    public float[] getDisplayedCornerPositions(Matrix4f modelMatrix) {
        JointPalette p = computePalette(modelMatrix);
        float[] baked = positions();
        return partPalette.deform(baked != null ? baked : new float[0], p);
    }

    /**
     * True while the drawn model differs from its baked vertices (a part / bone gizmo drag, a preview pose): the
     * CPU-side element overlays and picking still show the baked positions, so viewports hide them meanwhile.
     */
    public boolean isDisplayDeformed() {
        return partManager.isTransformInteractionActive() || partPalette.lastFillDeformed(partManager);
    }

    /** Rebinds corners to palette slots when the structure or the skins changed. */
    private void refreshPartSkin() {
        paletteMesh = rebuildPipeline.getLastRenderMesh();
        partPalette.refresh(partManager);
    }

    // The render mesh the corner bindings were last refreshed against, and the binding version on the GPU.
    private RenderMesh paletteMesh;
    private long uploadedSkinVersion = -1;

    /**
     * Brings the GPU mesh up to date with the latest derivation: positions only
     * for a vertex drag (only the touched corner ranges when the live derivation reported them, #175 INTEG), UVs only
     * when they actually changed, the material-sorted index buffer when triangles or face materials changed, the
     * corner normals' changed range, and the shape-key / vertex-group preview data when it changed.
     */
    private void syncGpu() {
        long span = EditCostStats.begin();
        try {
            syncGpuNow();
        } finally {
            EditCostStats.end(
                EditCostStats.Span.GPU_SYNC, span);
        }
    }

    private void syncGpuNow() {
        if (gpuState.positionsDirty()) {
            float[] positions = positions();
            int[] spans = gpuState.positionSpans();
            if (spans != null && positions != null && gpuMesh.vertexCount() * 3 == positions.length) {
                for (int i = 0; i < spans.length; i += 2) {
                    gpuMesh.updatePositionRange(positions, spans[i], spans[i + 1]);
                }
            } else {
                gpuMesh.updatePositions(positions);
            }
        }
        if (gpuState.uvsDirty()) {
            float[] uvs = texCoords();
            int[] spans = gpuState.uvSpans();
            if (spans != null && uvs != null && uploadedUvs != null && uploadedUvs.length == uvs.length) {
                for (int i = 0; i < spans.length; i += 2) {
                    gpuMesh.updateUvRange(uvs, spans[i], spans[i + 1]);
                    int from = spans[i] * 2;
                    int count = Math.min(spans[i + 1] * 2, uvs.length - from);
                    if (count > 0) System.arraycopy(uvs, from, uploadedUvs, from, count);
                }
            } else if (uploadedUvs == null || !Arrays.equals(uvs, uploadedUvs)) {
                gpuMesh.updateUvs(uvs);
                uploadedUvs = uvs != null ? uvs.clone() : null;
            }
        }
        if (gpuState.indicesDirty() || drawPlan == null) {
            partPalette.invalidate();
        }
        refreshPartSkin();
        PackedSkin skin = partPalette.packed();
        if (skin != null && partPalette.version() != uploadedSkinVersion) {
            uploadedSkinVersion = partPalette.version();
            // A skin that does not cover every uploaded corner must not be bound (the range attribute would be
            // read past its end); without one the palette's slot 0 (the model matrix) draws the whole mesh.
            boolean covers = skin.vertexCount() > 0 && skin.vertexCount() == getTotalVertexCount();
            gpuMesh.updateSkin(covers ? skin : null);
        }
        syncMorphs();
        if (gpuState.indicesDirty() || rebuildPipeline.isDrawBatchesDirty() || drawPlan == null || masksStale()) {
            uploadSortedIndices();
            rebuildPipeline.clearDrawBatchesDirty();
        }
        syncPreviewChoices();
        refreshBaseColors();
        if (gpuState.normalsDirty()) {
            syncNormals();
        }
        gpuState.clear();
    }

    /** Corner normals (smooth shading): only the changed range is re-sent; null = every corner flat. */
    private void syncNormals() {
        NativeModel.NormalUpdate update = model.cornerNormalsForUpload();
        short[] normals = update.values();
        if (normals == null) {
            if (normalsUploaded) gpuMesh.updateNormals(null);
            normalsUploaded = false;
            uploadedNormals = null;
            return;
        }
        if (!normalsUploaded || uploadedNormals == null || uploadedNormals.length != normals.length) {
            gpuMesh.updateNormals(normals);
            normalsUploaded = true;
            uploadedNormals = normals.clone();
            return;
        }
        if (update.count() == 0) return;
        int first = update.first();
        int count = update.count();
        gpuMesh.updateNormalsRange(normals, first, count);
        System.arraycopy(normals, first * 2, uploadedNormals, first * 2, count * 2);
    }

    /**
     * Re-sorts the triangles by material into the GPU index buffer; with vertex groups to preview, a mask plan is
     * built over that buffer (triangles keep their material run, so the batches stay valid) and its reordered
     * indices are uploaded instead.
     */
    private void uploadSortedIndices() {
        int[] indices = indices();
        int[] keys = model.triangleTextures();
        ModelDrawPlan.Sorted sorted = ModelDrawPlan.materialSorted(indices, keys);
        int[] upload = sorted.indices();
        ModelDrawPlan plan = sorted.plan();
        MaskPlan nextMask = buildMaskPlan(upload, keys);
        int[] permutation = null;
        if (nextMask != null) {
            upload = nextMask.indices();
            permutation = nextMask.permutation();
            plan = plan.withMaskPlan(nextMask);
        }
        gpuMesh.updateIndices(upload);
        drawPlan = plan;
        if (maskPlan != null && maskPlan != nextMask) {
            maskPlan.close();
        }
        maskPlan = nextMask;
        uploadedTriangleKeys = keys;
        uploadedMaskPermutation = permutation;
        uploadedTriangleOrder = null;
    }

    // =========================================================================
    // SHAPE KEY / VERTEX GROUP PREVIEW (#171 / #172 in the scene viewport, #175 INTEG)
    // =========================================================================

    /**
     * Feeds the scene viewport's preview of shape keys and vertex groups (null = none): the draw then deforms the
     * mesh by the preview weights on the GPU (morph targets mapped from the combined soup onto the render corners)
     * and leaves out the triangles of hidden groups (a mask plan over the uploaded index buffer). The overlays and the
     * CPU picking stay on the undeformed, unmasked mesh (Blender's edit cage).
     */
    public void setVertexDataPreview(VertexDataPreviewSource source) {
        if (source == vertexDataPreview) return;
        this.vertexDataPreview = source;
        morphsDataRevision = Long.MIN_VALUE;
        maskDataRevision = Long.MIN_VALUE;
        previewRevision = Long.MIN_VALUE;
        rebuildPipeline.markDrawBatchesDirty();
    }

    /** The preview source (null = none). */
    public VertexDataPreviewSource getVertexDataPreview() {
        return vertexDataPreview;
    }

    /** The appearance the lit / wireframe passes draw with (null without a preview source). */
    private ModelAppearance previewAppearance() {
        return vertexDataPreview != null ? appearance : null;
    }

    /** The preview appearance (morph weights, hidden groups) of the last sync - tests and diagnostics. */
    public ModelAppearance getPreviewAppearance() {
        return appearance;
    }

    /** The draw plan of the last sync (null before one) - tests and diagnostics. */
    public ModelDrawPlan getDrawPlan() {
        return drawPlan;
    }

    /**
     * The triangle order of the GPU index buffer ({@code order[slot]} = the render triangle - {@link #getIndices()}
     * order - drawn at triangle slot {@code slot}, i.e. what {@code gl_PrimitiveID} indexes): the material sort, then
     * the vertex-group mask plan's reorder when groups are previewed. Null before the first sync. GPU picking maps
     * primitive ids back through it.
     */
    public int[] getUploadedTriangleOrder() {
        if (uploadedTriangleOrder == null && uploadedTriangleKeys != null) {
            int[] order = ModelDrawPlan.materialSortOrder(uploadedTriangleKeys, uploadedTriangleKeys.length);
            if (uploadedMaskPermutation != null) {
                int[] masked = new int[uploadedMaskPermutation.length];
                for (int i = 0; i < masked.length; i++) masked[i] = order[uploadedMaskPermutation[i]];
                order = masked;
            }
            uploadedTriangleOrder = order;
        }
        return uploadedTriangleOrder;
    }

    /** True when the vertex-group data or the structure changed since the mask plan was built. */
    private boolean masksStale() {
        if (vertexDataPreview == null) {
            return maskPlan != null;
        }
        return vertexDataPreview.dataRevision() != maskDataRevision
            || rebuildPipeline.getLastRenderMesh() != maskMesh;
    }

    /** A mask plan over {@code sortedIndices} for the preview's vertex groups, or null (no source / no groups). */
    private MaskPlan buildMaskPlan(int[] sortedIndices, int[] keys) {
        VertexDataPreviewSource source = vertexDataPreview;
        maskMesh = rebuildPipeline.getLastRenderMesh();
        maskDataRevision = source != null ? source.dataRevision() : Long.MIN_VALUE;
        if (source == null || sortedIndices.length == 0
                || !MaskPlan.isAvailable()) {
            return null;
        }
        VertexDataPreviewSource.SoupGroups groups = source.soupGroups();
        if (groups == null || groups.names().isEmpty()) {
            return null;
        }
        int corners = getTotalVertexCount();
        int[] src = model.cornerSources();
        // Soup vertex -> its corners (CSR), then every group row onto those corners.
        int soupCount = 0;
        for (int s : src) soupCount = Math.max(soupCount, s + 1);
        int[] start = new int[soupCount + 1];
        for (int s : src) if (s >= 0) start[s + 1]++;
        for (int i = 0; i < soupCount; i++) start[i + 1] += start[i];
        int[] fill = Arrays.copyOf(start, soupCount);
        int[] cornersOf = new int[start[soupCount]];
        for (int c = 0; c < src.length; c++) if (src[c] >= 0) cornersOf[fill[src[c]]++] = c;
        int groupCount = groups.names().size();
        int[] rowOffsets = new int[groupCount + 1];
        int[] rowVertices = new int[64];
        float[] rowWeights = new float[64];
        int rows = 0;
        for (int g = 0; g < groupCount; g++) {
            for (int r = groups.rowOffsets()[g]; r < groups.rowOffsets()[g + 1]; r++) {
                int s = groups.vertices()[r];
                if (s < 0 || s >= soupCount) continue;
                for (int k = start[s]; k < start[s + 1]; k++) {
                    if (rows == rowVertices.length) {
                        rowVertices = Arrays.copyOf(rowVertices, rows * 2);
                        rowWeights = Arrays.copyOf(rowWeights, rows * 2);
                    }
                    rowVertices[rows] = cornersOf[k];
                    rowWeights[rows++] = groups.weights() == null ? 1f : groups.weights()[r];
                }
            }
            rowOffsets[g + 1] = rows;
        }
        // Key of each sorted triangle = its material run (the mask plan never moves a triangle out of its run).
        int[] order = ModelDrawPlan.materialSortOrder(keys, keys.length);
        int[] slotKeys = new int[order.length];
        for (int t = 0; t < order.length; t++) slotKeys[t] = keys[order[t]];
        try {
            return MaskPlan.create(sortedIndices, corners, slotKeys, groups.names(),
                    rowOffsets, Arrays.copyOf(rowVertices, rows), Arrays.copyOf(rowWeights, rows));
        } catch (RuntimeException e) {
            logger.warn("Vertex-group preview unavailable: {}", e.getMessage());
            return null;
        }
    }

    /** Uploads the shape keys as corner morph targets when the data or the structure changed. */
    private void syncMorphs() {
        VertexDataPreviewSource source = vertexDataPreview;
        if (source == null) {
            if (cornerMorphs != null) {
                gpuMesh.updateMorphs(null);
                cornerMorphs.close();
                cornerMorphs = null;
            }
            return;
        }
        long revision = source.dataRevision();
        RenderMesh rm = rebuildPipeline.getLastRenderMesh();
        if (revision == morphsDataRevision && rm == morphsMesh
                && (cornerMorphs == null || cornerMorphs.vertexCount() == gpuMesh.vertexCount())) {
            return;
        }
        morphsDataRevision = revision;
        morphsMesh = rm;
        previewRevision = Long.MIN_VALUE; // the weights follow the targets
        RigMorphs next = null;
        int[] src = model.cornerSources();
        if (src.length == gpuMesh.vertexCount()) {
            try (RigMorphs soup = source.soupMorphs()) {
                if (soup != null && soup.targetCount() > 0) {
                    int[] clamped = new int[src.length];
                    for (int c = 0; c < src.length; c++) clamped[c] = src[c] < soup.vertexCount() ? src[c] : -1;
                    next = soup.remap(src.length, clamped);
                }
            } catch (RuntimeException e) {
                logger.warn("Shape-key preview unavailable: {}", e.getMessage());
                next = null;
            }
        }
        gpuMesh.updateMorphs(next);
        if (cornerMorphs != null) cornerMorphs.close();
        cornerMorphs = next;
    }

    /** Copies the preview choices (slider weights, hidden groups) into the appearance when they changed. */
    private void syncPreviewChoices() {
        VertexDataPreviewSource source = vertexDataPreview;
        if (source == null) return;
        long revision = source.previewRevision();
        if (revision == previewRevision) return;
        previewRevision = revision;
        float[] weights = source.previewWeights();
        appearance.setMorphWeights(cornerMorphs != null && weights != null
                && weights.length == cornerMorphs.targetCount() ? weights : null);
        appearance.setHiddenGroups(source.hiddenGroups());
    }

    /** The parts' face ranges in the render mesh (shading store ownership). */
    private List<ModelShading.PartSpan> partSpans() {
        if (partManager == null) {
            return List.of();
        }
        List<ModelShading.PartSpan> out = new ArrayList<>();
        for (ModelPartDescriptor part : partManager.getAllParts()) {
            MeshRange r = part.meshRange();
            if (r != null) {
                out.add(new ModelShading.PartSpan(
                    part.id(), r.faceStart(), r.faceCount()));
            }
        }
        return out;
    }

    /**
     * The model's smooth shading (#169): Shade Smooth / Flat / Auto Smooth, sharp edges, custom normals, OMO 1.9
     * load / save. Edits through it mark the GPU normals dirty; undo snapshots capture it.
     */
    public ModelShading getShading() {
        return shading;
    }

    /**
     * The corner normals the GPU draws with (octahedral snorm16 pairs per render corner, the FLAT marker for flat
     * corners), or null when nothing is smooth. GL-free (tests, diagnostics).
     */
    public short[] getCornerNormals() {
        return shading.cornerNormals();
    }

    // Batch key (a material's texture id) → its OMO 1.9 base colour, refreshed every sync (materials are few).
    private final Map<Integer, float[]> baseColorByTexture = new java.util.HashMap<>();

    /** The lit pass's textures: texture × base colour, the runtime rule (MaterialTextures.baseColorFor). */
    private final MaterialTextures batchTextures = new MaterialTextures() {
        @Override
        public int textureFor(int materialId) {
            return textureForBatch(materialId);
        }

        @Override
        public float[] baseColorFor(int materialId) {
            return materialId > 0 ? baseColorByTexture.get(materialId) : null;
        }
    };

    private void refreshBaseColors() {
        baseColorByTexture.clear();
        for (MaterialDefinition m : faceTextureManager.getAllMaterials()) {
            float[] base = m.properties().baseColor();
            if (base != null && m.textureId() > 0) {
                baseColorByTexture.put(m.textureId(), base);
            }
        }
    }

    /** Batch key → texture: a material texture, else the model texture, else untextured (0). */
    private int textureForBatch(int key) {
        if (key > 0) {
            return key;
        }
        return Math.max(0, textureId);
    }

    /** GPU-sync dirty state (tests and edit-cost diagnostics). */
    public MeshGpuState getGpuState() {
        return gpuState;
    }

    /** Bytes this model has sent to the GPU since {@link #initialize()} (0 before). */
    public long getUploadedGpuBytes() {
        return gpuMesh != null ? gpuMesh.uploadedBytes() : 0L;
    }

    // =========================================================================
    // MOVING VERTICES
    // =========================================================================

    /** Moves the vertex at a render corner. A drag frame, like {@link #moveVertices}. */
    public void updateVertexPosition(int globalIndex, Vector3f position) {
        if (!rebuildPipeline.moveCorner(globalIndex, position)) {
            logger.warn("Vertex corner index {} has no mapped vertex", globalIndex);
        }
    }

    /**
     * New positions for the vertices at the first corners of the render mesh, {@code x, y, z} each. Corners change with every
     * structural edit: take the array after it.
     */
    public void updateVertexPositions(float[] positions) {
        RenderMesh rm = rebuildPipeline.getLastRenderMesh();
        if (positions == null || rm == null || rm.cornerCount() == 0) return;
        if (positions.length / 3 != rm.cornerCount()) {
            logger.warn("Bulk position array has {} vertices but the mesh has {} corners: likely captured before an edit; "
                + "applying the common prefix", positions.length / 3, rm.cornerCount());
        }
        model.moveCorners(positions);
    }

    /**
     * A drag frame: moves vertices (unique vertex ids), with one notification for all of them. Projected UVs, triangles and
     * topology follow. Call {@link #commitVertexPositions()} when the interaction ends.
     *
     * @param positions {@code x, y, z} per id
     */
    public void moveVertices(int[] uniqueVertexIds, float[] positions) {
        rebuildPipeline.moveVertices(uniqueVertexIds, positions);
    }

    /** Ends an interactive position edit ({@link #moveVertices}). */
    public void commitVertexPositions() {
        rebuildPipeline.commitPositions();
    }

    /**
     * Until {@link #endDeferredRebuild()} edits derive nothing: a load of several steps (parts, face textures, UVs) then
     * derives once. What is derived is stale in between. Always pair in try/finally; they nest.
     */
    public void beginDeferredRebuild() {
        model.beginDefer();
    }

    /** Ends {@link #beginDeferredRebuild()}: the outermost end derives, if anything asked for it. */
    public void endDeferredRebuild() {
        model.endDefer();
    }

    // =========================================================================
    // THE RENDER MESH
    // =========================================================================

    /** The live triangle indices (render corners, 3 per triangle) WITHOUT a copy: read only, until the next derivation. */
    public int[] triangleIndicesView() {
        return indices();
    }

    /** The live corner positions ({@code x, y, z} each) WITHOUT a copy: read only. */
    public float[] meshVertexPositionsView() {
        return positions();
    }

    /** Position of a render corner, or null. */
    public Vector3f getVertexPosition(int globalIndex) {
        float[] p = positions();
        return p == null || globalIndex < 0 || globalIndex * 3 + 2 >= p.length ? null
            : new Vector3f(p[globalIndex * 3], p[globalIndex * 3 + 1], p[globalIndex * 3 + 2]);
    }

    /** Render corners. */
    public int getTotalVertexCount() {
        float[] p = positions();
        return p != null ? p.length / 3 : 0;
    }

    public float[] getAllMeshVertexPositions() {
        float[] p = positions();
        return p != null ? p.clone() : null;
    }

    public float[] getTexCoords() {
        float[] uvs = texCoords();
        return uvs != null ? uvs.clone() : null;
    }

    public int[] getIndices() {
        int[] indices = indices();
        return indices != null ? indices.clone() : null;
    }

    public int[] getTriangleIndices() {
        return getIndices();
    }

    public int getTriangleCount() {
        int[] indices = indices();
        return indices != null ? indices.length / 3 : 0;
    }

    /** The face each triangle belongs to, or null without triangles. */
    public int[] getTriangleToFaceMapping() {
        return hasTriangleToFaceMapping() ? rebuildPipeline.getLastRenderMesh().triangleToFaceId().clone() : null;
    }

    public boolean hasTriangleToFaceMapping() {
        return getTriangleCount() > 0;
    }

    /** The face of a triangle, or -1. */
    public int getOriginalFaceIdForTriangle(int triangleIndex) {
        return triangleIndex < 0 || triangleIndex >= getTriangleCount() ? -1
            : rebuildPipeline.getLastRenderMesh().triangleToFaceId()[triangleIndex];
    }

    /** How many faces there are (their ids may go higher). */
    public int getFaceCount() {
        return (getTotalVertexCount() - getTriangleCount()) / 2; // a face of n corners has n - 2 triangles
    }

    public int getOriginalFaceCount() {
        return getFaceCount();
    }

    /** The edges of each face, counted face by face. */
    public int getEdgeCount() {
        return getTotalVertexCount();
    }

    /** Box around the render mesh. */
    public ModelBounds getModelBounds() {
        float[] b = model.bounds();
        if (b == null) return ModelBounds.EMPTY;
        return new ModelBounds(new Vector3f(b[0], b[1], b[2]), new Vector3f(b[3], b[4], b[5]),
            new Vector3f((b[0] + b[3]) * 0.5f, (b[1] + b[4]) * 0.5f, (b[2] + b[5]) * 0.5f),
            new Vector3f(b[3] - b[0], b[4] - b[1], b[5] - b[2]));
    }

    /** With true every face draws untextured in the lighting's base colour (Blender's solid view). */
    public void setForceUnrendered(boolean forceUnrendered) {
        this.forceUnrendered = forceUnrendered;
    }

    // =========================================================================
    // UNIQUE VERTICES, TOPOLOGY
    // =========================================================================

    /** Position of a vertex, or null. */
    public Vector3f getUniqueVertexPosition(int uniqueIndex) {
        return rebuildPipeline.getEditableMesh().isValidVertex(uniqueIndex)
            ? rebuildPipeline.getEditableMesh().position(uniqueIndex) : null;
    }

    /** The render corners of a vertex. */
    public int[] getMeshIndicesForUniqueVertex(int uniqueIndex) {
        return rebuildPipeline.cornersOf(uniqueIndex);
    }

    /** The vertex at a render corner, or -1. */
    public int getUniqueIndexForMeshVertex(int meshIndex) {
        return rebuildPipeline.vertexAt(meshIndex);
    }

    /** {@code x, y, z} per vertex, or null without any. */
    public float[] getAllUniqueVertexPositions() {
        return getUniqueVertexCount() == 0 ? null : rebuildPipeline.getEditableMesh().positionsCopy();
    }

    public int getUniqueVertexCount() {
        return rebuildPipeline.getEditableMesh().vertexCount();
    }

    public MeshTopology getTopology() {
        return rebuildPipeline.getTopology();
    }

    // =========================================================================
    // LISTENERS
    // =========================================================================

    public void addMeshChangeListener(MeshChangeListener listener) {
        changeNotifier.addListener(listener);
    }

    public void removeMeshChangeListener(MeshChangeListener listener) {
        changeNotifier.removeListener(listener);
    }

    // =========================================================================
    // EDITS
    // =========================================================================

    private static boolean applied(boolean done, String what) {
        if (!done) logger.warn("{}: does not apply to this selection", what);
        return done;
    }

    /**
     * Adds a vertex where {@code midpointPosition} lies along the edge between the vertices at the two endpoints.
     *
     * @return its first render corner, or -1
     */
    public int applyEdgeSubdivisionByPosition(Vector3f midpointPosition, Vector3f endpoint1, Vector3f endpoint2) {
        if (midpointPosition == null || endpoint1 == null || endpoint2 == null) return -1;
        int vertex = model.subdivideEdgeAt(midpointPosition, endpoint1, endpoint2);
        return applied(vertex >= 0, "Subdivide edge") ? rebuildPipeline.cornersOf(vertex)[0] : -1;
    }

    /**
     * Adds one shared vertex on an edge.
     *
     * @param t where from A to B
     * @return the new vertex, or -1 when there is no such edge
     */
    public int subdivideEdgeAtParameter(int uniqueVertexA, int uniqueVertexB, float t) {
        int vertex = model.subdivideEdge(uniqueVertexA, uniqueVertexB, t, true);
        applied(vertex >= 0, "Subdivide edge");
        return vertex;
    }

    /** Joins two vertices by an edge across every face that has both. The halves share the face's texture region. */
    public boolean insertEdgeBetweenVertices(int uniqueVertexA, int uniqueVertexB) {
        return applied(model.splitFaces(uniqueVertexA, uniqueVertexB, true) > 0, "Insert edge");
    }

    public boolean deleteFace(int faceId) {
        return applied(model.deleteFace(faceId, true), "Delete face");
    }

    public boolean createFaceFromVertices(int[] selectedUniqueVertices) {
        return createFaceFromVertices(selectedUniqueVertices, MaterialDefinition.DEFAULT.materialId());
    }

    /** A face over the vertices in this order. */
    public boolean createFaceFromVertices(int[] selectedUniqueVertices, int activeMaterialId) {
        return applied(model.createFace(selectedUniqueVertices, activeMaterialId, true) >= 0, "Create face");
    }

    /**
     * Merges vertices into {@code keepUniqueVertexId}: faces share it afterwards, edges between merged vertices collapse, and
     * faces without area go. Positions are not touched: move the vertices together first.
     */
    public boolean mergeVertices(int keepUniqueVertexId, int[] mergedUniqueVertexIds) {
        return applied(model.mergeVertices(keepUniqueVertexId, mergedUniqueVertexIds, true) > 0, "Merge vertices");
    }

    /**
     * What dropping vertices onto others means: each merges into the nearest other vertex at its place
     * ({@link ModelingConstants#POSITION_MATCH_EPSILON}) that a face uses.
     *
     * @return true if any did; selections are stale then
     */
    public boolean mergeCoincidentVertices(int[] droppedUniqueVertexIds) {
        return model.mergeCoincident(droppedUniqueVertexIds) > 0;
    }

    /**
     * Scales the faces' vertices about a pivot ({@code null} = their centre by area). Other faces that share them are pulled
     * along.
     */
    public boolean scaleFaces(int[] faceIds, float factor, Vector3f pivotOrNull) {
        return applied(model.scaleFaces(faceIds, factor, pivotOrNull, true) > 0, "Scale faces");
    }

    /**
     * Insets each face by itself, with borders of even width. The face keeps its id inside; the border quads get its material.
     *
     * @return the border quads, or {@code null} on failure
     */
    public int[] insetFaces(int[] faceIds, float amount) {
        return applied(model.insetFaces(faceIds, amount, true) > 0, "Inset faces") ? newQuads() : null;
    }

    /**
     * Extrudes each face by itself along its normal. The face keeps its id on the moved cap; the side quads get its material.
     *
     * @return the side quads, or {@code null} on failure
     */
    public int[] extrudeFaces(int[] faceIds, float offset) {
        return applied(model.extrudeFaces(faceIds, offset, true) > 0, "Extrude faces") ? newQuads() : null;
    }

    /** From {@code med_inset_faces} / {@code med_extrude_faces}: face, n, its n quads, its n vertices, and again. */
    private int[] newQuads() {
        int[] r = model.results();
        int[] quads = new int[r.length];
        int count = 0;
        for (int i = 0; i < r.length; i += 2 + 2 * r[i + 1]) {
            System.arraycopy(r, i + 2, quads, count, r[i + 1]);
            count += r[i + 1];
        }
        return Arrays.copyOf(quads, count);
    }

    // =========================================================================
    // TEXTURES
    // =========================================================================

    /** The texture of faces without a material of their own (0 = none). */
    public void setTexture(int textureId) {
        this.textureId = textureId;
    }

    public int getTextureId() {
        return textureId;
    }

    public void updateTextureRegion(int targetTextureId, int x, int y,
                                    int width, int height, byte[] rgbaBytes) {
        TextureGPUOperations.updateTextureRegion(targetTextureId, x, y, width, height, rgbaBytes);
    }

    public byte[] readTexturePixels(int gpuTextureId) {
        return TextureGPUOperations.readTexturePixels(gpuTextureId);
    }

    public int[] getTextureDimensions(int gpuTextureId) {
        return TextureGPUOperations.getTextureDimensions(gpuTextureId);
    }

    public void setFaceMaterial(int faceId, int materialId) {
        setFaceMaterials(new int[] {faceId}, new int[] {materialId});
    }

    /**
     * Gives faces the whole texture of registered materials, and derives once.
     *
     * @param materialIds the material of the face at the same index
     */
    public void setFaceMaterials(int[] faceIds, int[] materialIds) {
        if (faceIds == null || materialIds == null || faceIds.length != materialIds.length) {
            throw new IllegalArgumentException(
                    "faceIds and materialIds must be non-null and the same length");
        }
        if (faceIds.length == 0) return;
        faceTextureManager.assignDefaultMappings(faceIds, materialIds);
        refreshUVs();
    }

    /** What {@link #packFaceTextures()} did. @param utilization share of the textures in use, 0 .. 1 */
    public record PackResult(int packedFaceCount, int shelfCount, float utilization) {
    }

    /** Lays the mapped faces of each material side by side in its texture, each in proportion to its size. */
    public PackResult packFaceTextures() {
        float[] stats = new float[2];
        int faces = model.packUVs(stats);
        if (faces > 0) refreshUVs();
        return new PackResult(faces, (int) stats[0], stats[1]);
    }

    /** A material id nobody has: the only place that hands them out, so that no two materials share one. */
    public int allocateMaterialId() {
        int maxExisting = 0;
        for (MaterialDefinition m : faceTextureManager.getAllMaterials()) {
            maxExisting = Math.max(maxExisting, m.materialId());
        }
        int id = materialIdCounter.getAndIncrement();
        if (id <= maxExisting) {
            id = maxExisting + 1;
            materialIdCounter.set(id + 1);
        }
        return id;
    }

    public FaceTextureManager getFaceTextureManager() {
        return faceTextureManager;
    }

    public void markDrawBatchesDirty() {
        rebuildPipeline.markDrawBatchesDirty();
    }

    /** Derives again, so that a change of the face textures shows. */
    public void refreshUVs() {
        rebuildPipeline.markDrawBatchesDirty();
        model.derive();
    }

    /**
     * After a file's face mappings were restored: a mapped face whose UVs are not the projection into its region (an imported
     * or hand-made layout) keeps them ({@link FaceTextureMapping#authoredUVs()}). One whose UVs are the projection, which is what
     * the editor saves, stays projected and follows later edits. Call before {@link #refreshUVs()}.
     *
     * @return the number of faces that keep their authored UVs
     */
    public int adoptAuthoredUVs() {
        return model.adoptAuthoredUVs(AUTHORED_UV_TOLERANCE);
    }

    /** UV distance under which loaded UVs count as the region projection (about a texel of a 4096 texture). */
    private static final float AUTHORED_UV_TOLERANCE = 2.5e-4f;

    // =========================================================================
    // PARTS
    // =========================================================================

    /** The model's parts. */
    public ModelPartManager getPartManager() {
        return partManager;
    }

    /**
     * Gives each face of a part a grey 16x16 texture and a material of its own, so that painting one touches no other. GL thread.
     *
     * @param part The part descriptor (must have a valid meshRange)
     */
    public void assignDefaultMaterialToPartFaces(ModelPartDescriptor part) {
        if (part == null || part.meshRange() == null) {
            logger.warn("Cannot assign default material: part or meshRange is null");
            return;
        }
        MeshRange range = part.meshRange();
        for (int faceId = range.faceStart(); faceId < range.faceStart() + range.faceCount(); faceId++) {
            int gpuTextureId = TextureGPUOperations.createBlank(16, 16);
            if (gpuTextureId <= 0) {
                logger.warn("Failed to create default texture for part '{}' face {}", part.name(), faceId);
                continue;
            }
            int materialId = allocateMaterialId();
            faceTextureManager.registerMaterial(new MaterialDefinition(materialId, "Face " + faceId, gpuTextureId,
                MaterialDefinition.RenderLayer.OPAQUE, MaterialDefinition.MaterialProperties.NONE));
            faceTextureManager.assignDefaultMapping(faceId, materialId);
        }
        refreshUVs();
        logger.info("Assigned per-face materials to part '{}' faces [{}-{})",
                part.name(), range.faceStart(), range.faceStart() + range.faceCount());
    }

    /**
     * Loads a file's mesh as the model's only part, with its face ids. The model starts afresh: textures and shading of an
     * earlier one go.
     */
    public void loadMeshDataAsPart(OMOFormat.MeshData meshData, String partName) {
        if (meshData == null || !meshData.hasCustomGeometry()) {
            logger.debug("No custom mesh data to load as part");
            return;
        }
        faceTextureManager.clear();
        shading.clear();
        readUVMode(meshData);
        partManager.importAsSinglePartFromGeometry(partName != null ? partName : "Root", PartMeshRebuilder.PartGeometry.of(
            meshData.vertices(), meshData.texCoords(), meshData.indices(), meshData.triangleToFaceId()));
        logger.info("Loaded mesh data as part '{}': {} vertices, {} triangles",
                partName, meshData.getVertexCount(), meshData.getTriangleCount());
    }

    // =========================================================================
    // FILES, UNDO
    // =========================================================================

    /** How a file says the UVs are laid out. Only kept: UVs are per face. */
    public void setUVMode(UVMode uvMode) {
        if (uvMode != null) this.uvMode = uvMode;
    }

    private void readUVMode(OMOFormat.MeshData meshData) {
        if (meshData.uvMode() == null) return;
        try {
            uvMode = UVMode.valueOf(meshData.uvMode());
        } catch (IllegalArgumentException e) {
            logger.warn("Unknown UV mode '{}', defaulting to FLAT", meshData.uvMode());
            uvMode = UVMode.FLAT;
        }
    }

    /** Loads a mesh without parts; textures and shading of an earlier one go. */
    public void loadMeshData(OMOFormat.MeshData meshData) {
        shading.clear();
        if (meshData == null || !meshData.hasCustomGeometry()) {
            logger.debug("No custom mesh data to load");
            return;
        }
        MeshImporter.checkVertices(meshData.vertices());
        readUVMode(meshData);
        model.load(meshData.vertices(), meshData.texCoords(), meshData.indices(), meshData.triangleToFaceId(), true);
        logger.info("Loaded custom mesh data: {} shared vertices, {} faces, uvMode={}", getUniqueVertexCount(),
            getFaceCount(), uvMode);
    }

    /** The render mesh as files keep it, or null when it is empty. */
    public OMOFormat.MeshData toMeshData() {
        RenderMesh rm = rebuildPipeline.getLastRenderMesh();
        if (rm == null || rm.cornerCount() == 0) {
            logger.warn("No mesh data available to snapshot");
            return null;
        }
        return new OMOFormat.MeshData(rm.vertices().clone(), rm.texCoords().clone(), rm.indices().clone(),
            rm.triangleToFaceId().clone(), uvMode.name());
    }

    /** The mesh, its textures and its shading, exactly: what an undo step goes back to. */
    public EditableMeshSnapshot captureSnapshot() {
        return new EditableMeshSnapshot(model.capture());
    }

    /** Back to a {@link #captureSnapshot()}, exactly. */
    public void restoreSnapshot(EditableMeshSnapshot snapshot) {
        restoreSnapshot(snapshot, null);
    }

    /**
     * Undoes or redoes a step between two snapshots: back to {@code snapshot} from {@code since}. A part that was moved, added or
     * hidden after the step, without a step of its own, stays so.
     */
    public void restoreSnapshot(EditableMeshSnapshot snapshot, EditableMeshSnapshot since) {
        partManager.restore(() -> model.restore(snapshot.model(), since != null ? since.model() : null));
    }

    // =========================================================================
    // OUTLINES
    // =========================================================================

    /** The outline of every face, or null without any. */
    public FaceExtractor.FaceExtractionResult extractFaceData() {
        return FaceExtractor.extractFaceData(model);
    }

    /** A face's corners inside its texture region (every x, every y; 0 .. 1), or null when it is not mapped. */
    public float[][] extractFacePolygonFromUVs(int faceId) {
        float[] flat = model.faceInRegion(faceId);
        return flat == null ? null : FaceProjectionUtil.split(flat);
    }

    /** The edges of each face, face by face: 6 floats an edge. */
    public float[] extractEdgePositions() {
        float[] edges = model.edgeSegments();
        return edges != null ? edges : new float[0];
    }
}
