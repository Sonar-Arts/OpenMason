package com.openmason.main.systems.rendering.model.editing.subrenders.edge;

import com.openmason.engine.modeling.core.EditCostStats;
import com.openmason.engine.rendering.shaders.ShaderProgram;
import com.openmason.engine.modeling.EditableModel;
import com.openmason.engine.modeling.MeshChangeListener;
import com.openmason.main.systems.rendering.model.editing.subrenders.DirtySpans;
import com.openmason.main.systems.rendering.model.editing.subrenders.MeshOverlayTheme;
import com.openmason.main.systems.rendering.model.editing.subrenders.vertex.VertexRenderer;
import com.openmason.engine.modeling.topology.MeshEdge;
import com.openmason.engine.modeling.topology.MeshTopology;
import com.openmason.engine.rendering.viewer.ViewerRenderContext;
import org.joml.Matrix4f;
import org.joml.Vector3f;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;


import static org.lwjgl.opengl.GL11.*;
import static org.lwjgl.opengl.GL15.*;
import static org.lwjgl.opengl.GL20.*;
import static org.lwjgl.opengl.GL30.*;

/**
 * Renders model edges as lines in the 3D viewport.
 *
 * <p>The interleaved VBO has a CPU mirror. Vertex moves write the mirror and mark dirty ranges;
 * each frame flushes them in one upload. This renderer draws the wireframe only.
 *
 * <p><b>Thread Safety:</b> This class is not thread-safe. All methods must be called
 * from the OpenGL context thread.
 *
 * <p><b>Data Format:</b> Edges are stored in an interleaved VBO format with 6 floats
 * per vertex (x, y, z, r, g, b).
 *
 * @see VertexRenderer
 */
public class EdgeRenderer implements MeshChangeListener {

    private static final Logger logger = LoggerFactory.getLogger(EdgeRenderer.class);

    /** Default line width for edge rendering in pixels. */
    private static final float DEFAULT_LINE_WIDTH = 1.5f;

    /**
     * Depth range far value for edge rendering.
     * Slightly less than 1.0 to bias coplanar edges toward the camera.
     * Must be very close to 1.0 to avoid back-face edges bleeding through front faces.
     */
    private static final double EDGE_DEPTH_RANGE_FAR = 0.99999;

    /** Normal intensity for edge rendering. */
    private static final float NORMAL_INTENSITY = 1.0f;

    /** Number of vertices per edge (start and end points). */
    private static final int VERTICES_PER_EDGE = 2;

    /** Number of floats per edge position (2 endpoints × 3 coordinates). */
    private static final int FLOATS_PER_EDGE = 6;

    /** Floats per VBO vertex (position + color). */
    private static final int FLOATS_PER_VERTEX = 6;

    /** Vertex attribute stride in bytes (position + color: 6 floats). */
    private static final int VERTEX_STRIDE_BYTES = FLOATS_PER_VERTEX * Float.BYTES;

    /** Color attribute offset in bytes (after 3 position floats). */
    private static final int COLOR_OFFSET_BYTES = 3 * Float.BYTES;

    // OpenGL resources
    private int vao = 0;
    private int vbo = 0;

    /** Number of edges currently loaded. */
    private int edgeCount = 0;

    /** Whether the renderer has been initialized. */
    private boolean initialized = false;

    /** Whether edge rendering is enabled. */
    private boolean enabled = false;

    /** Line width for edge rendering in pixels. */
    private float lineWidth = DEFAULT_LINE_WIDTH;

    private final Vector3f edgeColor = MeshOverlayTheme.EDGE;

    /** Cached edge positions [x1,y1,z1, x2,y2,z2, ...]. */
    private float[] edgePositions = null;

    /** CPU mirror of the interleaved VBO (position + color per edge endpoint). */
    private float[] vboData = null;
    private final DirtySpans dirty = new DirtySpans();

    // Topology index for O(1) adjacency queries
    private MeshTopology topology = null;

    /**
     * Reference to EditableModel for observer pattern.
     * Receives notifications when vertex positions change or geometry is rebuilt.
     */
    private EditableModel modelRenderer;

    /**
     * Set the EditableModel that this EdgeRenderer observes.
     * Registers as a MeshChangeListener to receive index-based updates.
     *
     * @param renderer The EditableModel to observe, or null to disconnect
     */
    public void setModelRenderer(EditableModel renderer) {
        if (this.modelRenderer != null) {
            this.modelRenderer.removeMeshChangeListener(this);
        }

        this.modelRenderer = renderer;

        if (renderer != null) {
            renderer.addMeshChangeListener(this);
            rebuildFromModel();
        }

        logger.debug("EdgeRenderer {} model renderer",
            renderer != null ? "connected to" : "disconnected from");
    }

    /**
     * Get the associated EditableModel.
     *
     * @return The model renderer, or null if not set
     */
    public EditableModel getModelRenderer() {
        return modelRenderer;
    }

    /**
     * Initializes the edge renderer and allocates OpenGL resources.
     * Creates a VAO and VBO with interleaved vertex attributes (position + color).
     *
     * @throws RuntimeException if OpenGL resource allocation fails
     */
    public void initialize() {
        if (initialized) {
            return;
        }

        try {
            vao = glGenVertexArrays();
            vbo = glGenBuffers();

            glBindVertexArray(vao);
            glBindBuffer(GL_ARRAY_BUFFER, vbo);
            glBufferData(GL_ARRAY_BUFFER, 0, GL_DYNAMIC_DRAW);

            glVertexAttribPointer(0, 3, GL_FLOAT, false, VERTEX_STRIDE_BYTES, 0);
            glEnableVertexAttribArray(0);
            glVertexAttribPointer(1, 3, GL_FLOAT, false, VERTEX_STRIDE_BYTES, COLOR_OFFSET_BYTES);
            glEnableVertexAttribArray(1);

            glBindVertexArray(0);
            glBindBuffer(GL_ARRAY_BUFFER, 0);

            initialized = true;

        } catch (Exception e) {
            logger.error("Failed to initialize EdgeRenderer", e);
            cleanup();
            throw new RuntimeException("EdgeRenderer initialization failed", e);
        }
    }

    /**
     * Update edge data from EditableModel (EditableModel is single source of truth).
     * This method gets edge data directly from EditableModel instead of extracting from ModelDefinition.
     * EditableModel provides the authoritative mesh topology after any subdivisions or modifications.
     */
    public void updateEdgeDataFromModel() {
        if (!initialized) {
            logger.warn("EdgeRenderer not initialized, cannot update edge data");
            return;
        }

        if (modelRenderer == null) {
            logger.warn("EditableModel not set");
            edgeCount = 0;
            edgePositions = null;
            return;
        }

        try {
            float[] extractedPositions = modelRenderer.extractEdgePositions();
            if (extractedPositions == null || extractedPositions.length % FLOATS_PER_EDGE != 0) {
                logger.warn("Edge extraction failed, clearing edge data");
                edgeCount = 0;
                edgePositions = null;
                return;
            }
            uploadAll(extractedPositions);
            logger.debug("Updated edge data from EditableModel: {} edges", edgeCount);
        } catch (Exception e) {
            logger.error("Error updating edge data from EditableModel", e);
        }
    }

    /** Builds the mirror (positions + baked colours) for {@code positions} and uploads it whole. */
    private void uploadAll(float[] positions) {
        edgePositions = positions;
        edgeCount = positions.length / FLOATS_PER_EDGE;
        int vertices = edgeCount * VERTICES_PER_EDGE;
        vboData = new float[vertices * FLOATS_PER_VERTEX];
        for (int v = 0; v < vertices; v++) {
            System.arraycopy(positions, v * 3, vboData, v * FLOATS_PER_VERTEX, 3);
            int o = v * FLOATS_PER_VERTEX + 3;
            vboData[o] = edgeColor.x;
            vboData[o + 1] = edgeColor.y;
            vboData[o + 2] = edgeColor.z;
        }
        dirty.clear();
        glBindBuffer(GL_ARRAY_BUFFER, vbo);
        glBufferData(GL_ARRAY_BUFFER, vboData, GL_DYNAMIC_DRAW);
        EditCostStats.count(EditCostStats.Counter.BUFFER_UPLOADS, 1);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
    }

    /**
     * Renders every edge as a line in one draw.
     *
     * @param shader the shader program to use for rendering
     * @param context the render context containing camera matrices
     * @param modelMatrix the model transformation matrix (for gizmo transforms)
     */
    public void render(ShaderProgram shader, ViewerRenderContext context, Matrix4f modelMatrix) {
        if (!initialized || !enabled || edgeCount == 0) {
            return;
        }

        try {
            dirty.flush(vbo, vboData);

            shader.use();
            Matrix4f viewMatrix = context.getCamera().getViewMatrix();
            Matrix4f projectionMatrix = context.getCamera().getProjectionMatrix();
            Matrix4f mvpMatrix = new Matrix4f(projectionMatrix).mul(viewMatrix).mul(modelMatrix);
            shader.setMat4("uMVPMatrix", mvpMatrix);
            shader.setFloat("uIntensity", NORMAL_INTENSITY);

            // Configure OpenGL state — depth range bias prevents z-fighting on coplanar cut edges
            glLineWidth(lineWidth);
            int prevDepthFunc = glGetInteger(GL_DEPTH_FUNC);
            glDepthFunc(GL_LEQUAL);
            glDepthRange(0.0, EDGE_DEPTH_RANGE_FAR);
            glBindVertexArray(vao);

            glDrawArrays(GL_LINES, 0, edgeCount * VERTICES_PER_EDGE);
            EditCostStats.count(EditCostStats.Counter.DRAW_CALLS, 1);

            glBindVertexArray(0);
            glDepthRange(0.0, 1.0);
            glDepthFunc(prevDepthFunc);

        } catch (Exception e) {
            logger.error("Error rendering edges", e);
        } finally {
            glUseProgram(0);
        }
    }

    /**
     * Cleans up OpenGL resources.
     * Deletes the VAO and VBO, freeing GPU memory.
     *
     * <p>It is safe to call this method multiple times or when not initialized.
     */
    public void cleanup() {
        if (modelRenderer != null) {
            modelRenderer.removeMeshChangeListener(this);
            modelRenderer = null;
        }

        if (vao != 0) {
            glDeleteVertexArrays(vao);
            vao = 0;
        }
        if (vbo != 0) {
            glDeleteBuffers(vbo);
            vbo = 0;
        }
        edgeCount = 0;
        vboData = null;
        dirty.clear();
        initialized = false;
    }

    // =========================================================================
    // MESH CHANGE LISTENER IMPLEMENTATION - Index-based updates from EditableModel
    // =========================================================================

    /**
     * Called when a vertex position has been updated in EditableModel.
     * Updates all edges connected to the changed vertex using index-based lookup.
     */
    @Override
    public void onVertexPositionChanged(int uniqueIndex, Vector3f newPosition, int[] affectedMeshIndices) {
        long editCostSpan = EditCostStats.begin();
        try {
            if (!initialized || edgePositions == null || topology == null) {
                return;
            }
            updateEdgesConnectedToVertexByIndex(uniqueIndex, newPosition);
        } finally {
            EditCostStats.end(EditCostStats.Span.OVERLAY_MOVE, editCostSpan);
        }
    }

    /** Batched vertex moves (#175): mirror writes only, one flush in {@link #render}. */
    @Override
    public void onVertexPositionsChanged(int[] uniqueIndices, float[] positions, int[][] affectedMeshIndices) {
        long editCostSpan = EditCostStats.begin();
        try {
            if (!initialized || edgePositions == null || topology == null) {
                return;
            }
            for (int i = 0; i < uniqueIndices.length; i++) {
                writeEndpoints(uniqueIndices[i], positions[i * 3], positions[i * 3 + 1], positions[i * 3 + 2]);
            }
        } finally {
            EditCostStats.end(EditCostStats.Span.OVERLAY_MOVE, editCostSpan);
        }
    }

    /**
     * Called when the entire geometry has been rebuilt in EditableModel.
     * Triggers a full rebuild of edge data from the model.
     */
    @Override
    public void onGeometryRebuilt() {
        logger.debug("EdgeRenderer received geometry rebuild notification");
        rebuildFromModel();
    }

    /**
     * Called when the mesh topology has been rebuilt.
     * Stores the topology reference for O(1) adjacency queries.
     */
    @Override
    public void onTopologyRebuilt(MeshTopology topology) {
        this.topology = topology;
        logger.debug("EdgeRenderer received topology update: {} edges",
            topology != null ? topology.getEdgeCount() : 0);
    }

    private void rebuildFromModel() {
        long editCostSpan = EditCostStats.begin();
        try {
            rebuildFromModelNow();
        } finally {
            EditCostStats.end(EditCostStats.Span.EDGE_OVERLAY, editCostSpan);
        }
    }

    /**
     * Rebuild edge data from the associated EditableModel.
     * Called when initially connected or when geometry is rebuilt.
     * Uses MeshTopology for edge extraction when available.
     */
    private void rebuildFromModelNow() {
        if (modelRenderer == null || !initialized) {
            return;
        }

        MeshTopology topo = modelRenderer.getTopology();
        if (topo == null) {
            logger.debug("No topology available, clearing edge data");
            edgeCount = 0;
            edgePositions = null;
            vboData = null;
            this.topology = null;
            return;
        }

        this.topology = topo;

        int newEdgeCount = topo.getEdgeCount();
        float[] newEdgePositions = new float[newEdgeCount * FLOATS_PER_EDGE];
        float[] unique = modelRenderer.getAllUniqueVertexPositions();

        for (int e = 0; e < newEdgeCount; e++) {
            MeshEdge edge = topo.getEdge(e);
            int a = edge.vertexA() * 3;
            int b = edge.vertexB() * 3;
            if (unique != null && a >= 0 && b >= 0 && a + 2 < unique.length && b + 2 < unique.length) {
                int offset = e * FLOATS_PER_EDGE;
                System.arraycopy(unique, a, newEdgePositions, offset, 3);
                System.arraycopy(unique, b, newEdgePositions, offset + 3, 3);
            }
        }

        uploadAll(newEdgePositions);
        logger.debug("EdgeRenderer rebuilt from topology: {} edges", edgeCount);
    }

    // Getters and setters

    public boolean isEnabled() {
        return enabled;
    }

    public void setEnabled(boolean enabled) {
        this.enabled = enabled;
    }

    public boolean isInitialized() {
        return initialized;
    }

    /**
     * Updates edges connected to a single vertex using topology adjacency. Writes the CPU copies; the GPU buffer
     * receives the change at the next {@link #render} (one flush per frame).
     *
     * @param vertexIndex the unique vertex index that was moved
     * @param newPosition the new position for the vertex
     */
    public void updateEdgesConnectedToVertexByIndex(int vertexIndex, Vector3f newPosition) {
        if (!initialized) {
            logger.warn("Cannot update edges: renderer not initialized");
            return;
        }

        if (topology == null) {
            logger.warn("Cannot update edges by index: topology not available.");
            return;
        }
        writeEndpoints(vertexIndex, newPosition.x, newPosition.y, newPosition.z);
    }

    private void writeEndpoints(int vertexIndex, float x, float y, float z) {
        if (edgePositions == null || vboData == null) return;
        java.util.List<Integer> connectedEdgeIds = topology.getEdgesForVertex(vertexIndex);
        for (int edgeId : connectedEdgeIds) {
            if (edgeId < 0 || edgeId >= edgeCount) continue;
            MeshEdge edge = topology.getEdge(edgeId);
            if (edge == null) continue;
            if (edge.vertexA() == vertexIndex) writeEndpoint(edgeId, 0, x, y, z);
            if (edge.vertexB() == vertexIndex) writeEndpoint(edgeId, 1, x, y, z);
        }
    }

    private void writeEndpoint(int edgeId, int end, float x, float y, float z) {
        int p = edgeId * FLOATS_PER_EDGE + end * 3;
        edgePositions[p] = x;
        edgePositions[p + 1] = y;
        edgePositions[p + 2] = z;
        int o = (edgeId * VERTICES_PER_EDGE + end) * FLOATS_PER_VERTEX;
        vboData[o] = x;
        vboData[o + 1] = y;
        vboData[o + 2] = z;
        dirty.mark(o, o + 3);
    }

}
