package com.openmason.main.systems.viewport.viewportRendering;

import com.openmason.api.viewport.ViewportContentFrame;
import com.openmason.api.viewport.ViewportContentProvider;
import com.openmason.engine.rendering.viewer.ViewerRenderContext;
import com.openmason.engine.rendering.viewer.ViewerFrame;
import com.openmason.engine.rendering.viewer.ViewerPass;
import com.openmason.engine.rendering.viewer.ViewerPassOrder;
import com.openmason.engine.modeling.EditableModel;
import com.openmason.engine.rendering.viewer.gizmo.rendering.GizmoRenderer;
import com.openmason.engine.rendering.shaders.ShaderManager;
import com.openmason.engine.rendering.shaders.ShaderProgram;
import com.openmason.engine.rendering.shaders.ShaderType;
import com.openmason.main.systems.viewport.state.EditMode;
import com.openmason.main.systems.viewport.state.EditModeManager;
import com.openmason.main.systems.viewport.state.RenderingMode;
import com.openmason.main.systems.viewport.state.RenderingState;
import com.openmason.engine.rendering.viewer.transform.TransformState;
import com.openmason.main.systems.viewport.ViewportUIState;
import com.openmason.main.systems.rendering.model.editing.subrenders.edge.EdgeRenderer;
import com.openmason.main.systems.rendering.model.editing.subrenders.vertex.VertexRenderer;
import com.openmason.main.systems.rendering.model.editing.subrenders.face.FaceRenderer;
import org.joml.Matrix4f;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.util.List;
import java.util.function.Supplier;

import static org.lwjgl.opengl.GL11.*;

/**
 * Orchestrates the main rendering pipeline for the viewport.
 * Coordinates all render passes: grid → content → gizmo.
 * Follows Single Responsibility Principle - only handles render coordination.
 *
 * <h2>Render Pipeline Architecture</h2>
 * <p>The pipeline executes in ordered passes:
 * <ol>
 *   <li><b>Grid Pass</b> - Infinite grid background ({@link GridRenderer})</li>
 *   <li><b>Content Pass</b> - Block/Item/Model rendering ({@link EditableModel})</li>
 *   <li><b>Mesh Pass</b> - Vertices, edges, faces ({@link VertexRenderer}, {@link EdgeRenderer}, {@link FaceRenderer})</li>
 *   <li><b>UI Pass</b> - Gizmo overlays ({@link GizmoRenderer})</li>
 * </ol>
 *
 * <p>The pass sequence is hardcoded rather than registry-driven. The engine's
 * {@code rendering.api.RenderingController}/{@code RenderPass} pair looks like a fit but
 * is not: it forces one shared model matrix across all renderers and its five-value
 * enum cannot express the six steps above (note the 2.5 tier).
 *
 * @see com.openmason.engine.modeling.EditableModel
 */
public class ViewportRenderPipeline implements ViewerPass {

    private static final Logger logger = LoggerFactory.getLogger(ViewportRenderPipeline.class);

    /** Set from the ViewerFrame at the top of each render; never null while a pass runs. */
    private ViewerRenderContext context;
    private final ShaderManager shaderManager;

    // Session state this pass draws from, owned by the ViewportController.
    private final ViewportUIState viewportState;
    private final RenderingState renderingState;
    private final TransformState transformState;

    // Specialized renderers
    private final VertexRenderer vertexRenderer;
    private final EdgeRenderer edgeRenderer;
    private final FaceRenderer faceRenderer;

    // External renderers (blocks, items)

    /** Block / item / plugin content, drawn through the content-provider registry (#379). */
    private final List<ViewportContentProvider> builtinContent;
    private Supplier<List<ViewportContentProvider>> contentProviders = this::builtinContentProviders;

    // editable model (.OMO editable models)
    private final EditableModel modelRenderer;

    // Gizmo renderer
    private final GizmoRenderer gizmoRenderer;

    // Diagnostic throttling
    private long lastDiagnosticLogTime = 0;
    private static final long DIAGNOSTIC_LOG_INTERVAL_MS = 2000;

    // Vertex data caching to prevent unnecessary updates
    private boolean vertexDataNeedsUpdate = true;

    // Edge data caching to prevent unnecessary updates (same pattern as vertices)
    private boolean edgeDataNeedsUpdate = true;

    // Face data caching to prevent unnecessary updates (same pattern as edges)
    private boolean faceDataNeedsUpdate = true;

    /**
     * Create render pipeline with all required dependencies.
     */
    public ViewportRenderPipeline(ShaderManager shaderManager,
                                  EditableModel modelRenderer,
                                  GizmoRenderer gizmoRenderer,
                                  ViewportUIState viewportState,
                                  RenderingState renderingState,
                                  TransformState transformState) {
        this.shaderManager = shaderManager;
        this.viewportState = viewportState;
        this.renderingState = renderingState;
        this.transformState = transformState;
        this.vertexRenderer = new VertexRenderer();
        this.edgeRenderer = new EdgeRenderer();
        this.faceRenderer = new FaceRenderer();
        this.modelRenderer = modelRenderer;
        this.gizmoRenderer = gizmoRenderer;
        this.builtinContent = List.of();
    }

    /**
     * The asset content this pipeline draws itself besides the editable model: none since #88 (game
     * content — items, a game's texture sprites — is a plugin's own viewport content, #382).
     */
    public List<ViewportContentProvider> builtinContentProviders() {
        return builtinContent;
    }

    /** Where non-model content comes from (the registered viewport content providers). */
    public void setContentProviders(Supplier<List<ViewportContentProvider>> contentProviders) {
        this.contentProviders = contentProviders != null ? contentProviders : this::builtinContentProviders;
    }

    /**
     * Mark all mesh data (vertices, edges, faces) as needing update.
     * Call this when mesh data has been modified externally (e.g., after loading from file).
     * This forces the renderers to rebuild from the model on next render.
     */
    public void invalidateMeshData() {
        vertexDataNeedsUpdate = true;
        edgeDataNeedsUpdate = true;
        faceDataNeedsUpdate = true;
        logger.debug("Mesh data invalidated - will rebuild on next render");
    }

    /**
     * The model editor's contribution to a {@link ModelViewer} frame.
     *
     * <p>Runs the editor-only tiers in their historical order: content, mesh overlays,
     * gizmo. The grid is no longer here — it is a shared engine pass registered ahead of this one — and the framebuffer,
     * clear and GL state are the viewer's job.
     */
    @Override
    public void render(ViewerFrame frame) {
        // The private pass helpers below all read `context`; take it from the frame so
        // they need no signature changes.
        this.context = frame.context();

        closeFinishedTransformInteraction();

        // PASS 2: Render content (block/item/model)
        renderContent(viewportState, renderingState, transformState);
        com.openmason.main.systems.rendering.model.editing.picking.ModelPicking.afterModelDraw(shaderManager.modelRenderer(), modelRenderer, transformState.getTransformMatrix(), renderingState.getMode() == RenderingMode.BLOCK_MODEL); // #175 F4 ID-buffer picking

        // While a part gizmo drag or a preview pose moves the model through its GPU palette (#175 F2),
        // the CPU-side element overlays still hold the baked positions: hide them until
        // the release re-bakes, whose rebuild notifications refresh them.
        boolean modelDeformed = renderingState.getMode() == RenderingMode.BLOCK_MODEL
                && modelRenderer != null && modelRenderer.isDisplayDeformed();

        // PASS 3: Render mesh (vertices + edges + faces, debug overlay)
        // Vertex mode shows dots + wire; face mode shows wire + fills + face dots.
        if (viewportState.getShowVertices().get() && !modelDeformed) {
            EditMode editMode = EditModeManager.getInstance().getCurrentMode();
            // Always runs the mesh-data sync/wiring; skips the dots in FACE mode
            renderVertices(renderingState, transformState,
                    editMode == EditMode.NONE || editMode == EditMode.VERTEX);
            renderEdges(renderingState, transformState);
            if (editMode == EditMode.NONE || editMode == EditMode.FACE) {
                renderFaces(renderingState, transformState);  // Render face overlays LAST for proper blending
            }
        }

        // PASS 4: Render gizmo (after content, always in fill mode)
        if (gizmoRenderer != null && gizmoRenderer.isInitialized()) {
            renderGizmo();
        }
    }

    /**
     * Ends a part manager transform interaction the gizmo no longer drives (#175 F2): a model-level group drag
     * reports no end to its target, so the re-bake runs on the first frame after the gizmo stopped dragging.
     */
    private void closeFinishedTransformInteraction() {
        if (modelRenderer == null || modelRenderer.getPartManager() == null) return;
        var parts = modelRenderer.getPartManager();
        if (!parts.isTransformInteractionActive()) return;
        if (gizmoRenderer != null && gizmoRenderer.isInitialized() && gizmoRenderer.isDragging()) return;
        while (parts.isTransformInteractionActive()) {
            parts.endTransformInteraction();
        }
    }

    @Override
    public int order() {
        return ViewerPassOrder.CONTENT;
    }

    @Override
    public String name() {
        return "model-editor";
    }

    /**
     * Render content pass (block, item, or block model).
     */
    private void renderContent(ViewportUIState viewportState, RenderingState renderingState, TransformState transformState) {
        // Diagnostic logging (throttled)
        boolean shouldLog = shouldLogDiagnostics();

        if (shouldLog) {
            logger.trace("Render content - mode: {}, state: {}", renderingState.getMode(), renderingState.getStateDescription());
        }

        // The editable model draws itself; otherwise the first ready content provider draws.
        if (renderingState.getMode() == RenderingMode.BLOCK_MODEL) {
            // Render editable block model (.OMO)
            renderBlockModel(viewportState, transformState);
            return;
        }
        for (ViewportContentProvider provider : contentProviders.get()) {
            boolean ready;
            try {
                ready = provider.ready();
            } catch (RuntimeException e) {
                logger.error("Viewport content {} failed its ready check", provider.id(), e);
                continue;
            }
            if (ready) {
                renderProvider(provider, transformState);
                return;
            }
        }
        logger.trace("No content ready for rendering");
    }

    /** Binds the matrix shader with this frame's matrices and lets {@code provider} draw. */
    private void renderProvider(ViewportContentProvider provider, TransformState transformState) {
        try {
            ShaderProgram matrixShader = shaderManager.getShaderProgram(ShaderType.MATRIX);
            float[] vpArray = context.getViewProjectionArray();
            org.joml.Matrix4f model = transformState.getTransformMatrix();
            org.joml.Matrix4f view = context.getCamera().getViewMatrix();

            // Model-view matrix for flat shading, set before the content binds the shader again.
            matrixShader.use();
            matrixShader.setMat4("uViewMatrix", new org.joml.Matrix4f(view).mul(model));

            provider.render(new ViewportContentFrame() {
                @Override
                public ShaderProgram matrixShader() {
                    return matrixShader;
                }

                @Override
                public float[] viewProjection() {
                    return vpArray;
                }

                @Override
                public org.joml.Matrix4f modelMatrix() {
                    return model;
                }

                @Override
                public org.joml.Matrix4f viewMatrix() {
                    return view;
                }
            });
        } catch (Exception e) {
            logger.error("Error rendering viewport content {}", provider.id(), e);
        }
    }

    /**
     * Render the editable model (.OMO) through the engine model renderer — the
     * draw path and preview lighting games use for entity models — so the viewport
     * shows the model as it will look in game.
     */
    private void renderBlockModel(ViewportUIState viewportState, TransformState transformState) {
        try {
            if (!modelRenderer.isInitialized()) {
                logger.warn("Editable model GPU mesh not initialized");
                return;
            }

            org.joml.Matrix4f view = context.getCamera().getViewMatrix();
            org.joml.Matrix4f projection = context.getCamera().getProjectionMatrix();

            // Unrendered mode: flat gray like Blender solid view
            boolean unrendered = viewportState.getUnrenderedMode().get();
            modelRenderer.setForceUnrendered(unrendered);
            com.openmason.engine.rendering.model.draw.ModelLighting lighting = unrendered
                    ? com.openmason.engine.rendering.model.draw.ModelLighting.preview(view,
                            com.openmason.engine.rendering.viewer.passes.ModelInstancePass.UNRENDERED_GRAY)
                    : com.openmason.engine.rendering.model.draw.ModelLighting.preview(view);

            // Transform matrix includes position, rotation, scale from the gizmo
            modelRenderer.render(shaderManager.modelRenderer(), transformState.getTransformMatrix(),
                    view, projection, lighting);

        } catch (Exception e) {
            logger.error("Error rendering editable model", e);
        }
    }

    /**
     * Render gizmo pass.
     * Updates model bounds for auto-scaling before rendering.
     */
    private void renderGizmo() {
        try {
            gizmoRenderer.updateModelBounds(modelRenderer.getModelBounds());
            gizmoRenderer.render(
                context.getCamera().getViewMatrix(),
                context.getCamera().getProjectionMatrix()
            );
        } catch (Exception e) {
            logger.error("Error rendering gizmo", e);
        }
    }

    /**
     * Render vertices pass (Blender-style vertex visualization).
     * Note: Edge rendering is handled separately in renderEdges().
     *
     * @param drawPoints whether to draw the vertex dots; the mesh-data sync and
     *                   renderer wiring always run so edge/face renderers stay
     *                   connected even when dots are hidden (EDGE/FACE modes)
     */
    private void renderVertices(RenderingState renderingState, TransformState transformState, boolean drawPoints) {
        try {
            // Initialize vertex renderer if needed
            if (!vertexRenderer.isInitialized()) {
                vertexRenderer.initialize();
            }

            // Render vertices based on current rendering mode
            switch (renderingState.getMode()) {
                case BLOCK_MODEL:
                    // Editable .OMO block model rendering
                    // Only extract vertex data ONCE (in MODEL SPACE, no transform)
                    // Vertices will be transformed by model matrix in shader (like BlockModelRenderer)
                    if (vertexDataNeedsUpdate) {
                        vertexRenderer.updateVertexDataFromModel();

                        if (modelRenderer != null && modelRenderer.isInitialized()
                                && modelRenderer.getAllMeshVertexPositions() != null) {
                            // Initialize edge and face renderers BEFORE connecting to model
                            // This ensures rebuildFromModel() doesn't return early due to !initialized
                            if (!edgeRenderer.isInitialized()) {
                                edgeRenderer.initialize();
                            }
                            if (!faceRenderer.isInitialized()) {
                                faceRenderer.initialize();
                            }

                            // Wire all renderers to EditableModel as MeshChangeListeners
                            // This enables index-based updates (Observer pattern) instead of position matching
                            // EditableModel owns the unique-to-mesh mapping
                            vertexRenderer.setModelRenderer(modelRenderer);
                            edgeRenderer.setModelRenderer(modelRenderer);
                            faceRenderer.setEditableModel(modelRenderer);
                        }

                        vertexDataNeedsUpdate = false;
                        logger.trace("Vertex data extracted in model space");
                    }

                    if (drawPoints) {
                        ShaderProgram vertexShader = shaderManager.getShaderProgram(ShaderType.VERTEX);
                        vertexRenderer.render(vertexShader, context, transformState.getTransformMatrix());
                    }
                    break;

                case ITEM:
                    // Item rendering
                    // TODO: Implement vertex extraction for Item rendering
                    logger.trace("ITEM mode - vertices not yet supported");
                    break;
            }

        } catch (Exception e) {
            logger.error("Error rendering vertices", e);
        }
    }

    /**
     * Render edges pass (complements vertex rendering for mesh visualization).
     */
    private void renderEdges(RenderingState renderingState, TransformState transformState) {
        try {
            // Initialize edge renderer if needed
            if (!edgeRenderer.isInitialized()) {
                edgeRenderer.initialize();
            }

            // Render edges based on current rendering mode (mirrors vertex rendering)
            switch (renderingState.getMode()) {
                case BLOCK_MODEL:
                    // Editable .OMO block model rendering

                    // Only extract edge data ONCE (in MODEL SPACE, no transform)
                    // Edges will be transformed by model matrix in shader (like BlockModelRenderer)
                    if (edgeDataNeedsUpdate) {
                        // Check if edge renderer already has data from EditableModel
                        // (set up by setModelRenderer -> rebuildFromModel)
                        if (edgeRenderer.getModelRenderer() == null) {
                            // Standard cube - use cube parts (topology handles edge mapping)
                            edgeRenderer.updateEdgeDataFromModel();
                            logger.trace("Edge data extracted from cube parts in model space");
                        } else {
                            // Already has data from EditableModel - don't overwrite
                            logger.trace("Edge data already set from EditableModel");
                        }

                        edgeDataNeedsUpdate = false;
                    }

                    ShaderProgram basicShaderBlockModelEdge = shaderManager.getShaderProgram(ShaderType.BASIC);
                    edgeRenderer.render(basicShaderBlockModelEdge, context, transformState.getTransformMatrix());
                    break;

                case ITEM:
                    // Item rendering
                    // TODO: Implement edge extraction for Item rendering
                    logger.trace("ITEM mode - edges not yet supported");
                    break;
            }

        } catch (Exception e) {
            logger.error("Error rendering edges", e);
        }
    }

    /**
     * Render faces pass (semi-transparent overlays for hover/selection).
     * Renders LAST for proper blending on top of model.
     */
    private void renderFaces(RenderingState renderingState, TransformState transformState) {
        try {
            // Initialize face renderer if needed
            if (!faceRenderer.isInitialized()) {
                faceRenderer.initialize();
            }

            // Render faces based on current rendering mode (mirrors edge rendering)
            switch (renderingState.getMode()) {
                case BLOCK_MODEL:
                    // Editable .OMO block model rendering

                    // Only extract face data ONCE (in MODEL SPACE, no transform)
                    // Faces will be transformed by model matrix in shader (like BlockModelRenderer)
                    if (faceDataNeedsUpdate) {
                        // Face data managed by EditableModel via rebuildFromEditableModel()
                        logger.trace("Face data managed by topology-backed triangle rendering");
                        faceDataNeedsUpdate = false;
                    }

                    ShaderProgram faceLineShader = shaderManager.getShaderProgram(ShaderType.BASIC);
                    ShaderProgram faceFillShader = shaderManager.getShaderProgram(ShaderType.FACE);
                    ShaderProgram faceDotShader = shaderManager.getShaderProgram(ShaderType.VERTEX);
                    faceRenderer.render(faceLineShader, faceFillShader, faceDotShader,
                            context, transformState.getTransformMatrix());
                    break;

                case ITEM:
                    // Item rendering
                    // TODO: Implement face extraction for Item rendering
                    logger.trace("ITEM mode - faces not yet supported");
                    break;
            }

        } catch (Exception e) {
            logger.error("Error rendering faces", e);
        }
    }

    /**
     * Check if diagnostic logging should occur (throttled).
     */
    private boolean shouldLogDiagnostics() {
        long currentTime = System.currentTimeMillis();
        if ((currentTime - lastDiagnosticLogTime) >= DIAGNOSTIC_LOG_INTERVAL_MS) {
            lastDiagnosticLogTime = currentTime;
            return true;
        }
        return false;
    }

    /**
     * Gets the vertex renderer for external access (preferences, etc.).
     */
    public VertexRenderer getVertexRenderer() {
        return vertexRenderer;
    }

    /**
     * Gets the edge renderer for external access (preferences, etc.).
     */
    public EdgeRenderer getEdgeRenderer() {
        return edgeRenderer;
    }

    /**
     * Gets the face renderer for external access (preferences, etc.).
     */
    public FaceRenderer getFaceRenderer() {
        return faceRenderer;
    }

    /**
     * Gets the block model renderer for external access (vertex editing, etc.).
     */
    public EditableModel getBlockModelRenderer() {
        return modelRenderer;
    }

    /**
     * Clean up all render pipeline resources.
     */
    public void cleanup() {
        if (vertexRenderer.isInitialized()) {
            vertexRenderer.cleanup();
        }
        if (edgeRenderer.isInitialized()) {
            edgeRenderer.cleanup();
        }
        if (faceRenderer.isInitialized()) {
            faceRenderer.cleanup();
        }
        com.openmason.main.systems.rendering.model.editing.picking.ModelPicking.close(); // #175 F4
        logger.debug("ViewportRenderPipeline cleanup complete");
    }
}
