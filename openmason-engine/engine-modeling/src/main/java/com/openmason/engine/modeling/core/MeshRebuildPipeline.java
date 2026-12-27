package com.openmason.engine.modeling.core;

import com.openmason.engine.modeling.core.EditCostStats.Span;
import com.openmason.engine.modeling.core.NativeModel.Change;
import com.openmason.engine.modeling.editable.CendaMesh;
import com.openmason.engine.modeling.editable.EditableMesh;
import com.openmason.engine.modeling.editable.MeshImporter;
import com.openmason.engine.modeling.editable.RenderMesh;
import com.openmason.engine.modeling.editable.RenderMeshBuilder;
import com.openmason.engine.modeling.notification.MeshChangeNotifier;
import com.openmason.engine.modeling.topology.MeshTopology;
import org.joml.Vector3f;

import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;
import java.util.Arrays;

/**
 * The host's side of an edit. The native model ({@link NativeModel}) edits and derives; from the {@link Change} it reports
 * this keeps the Java copy of the render mesh up to date, marks what the GPU copy has to send again, and tells the
 * listeners. The GPU copy itself is synced at the next draw, so several edits in a frame upload once.
 *
 * <p>A drag frame ({@link #moveVertices}) updates the copy in place, only where corners moved: whoever holds
 * {@link #getLastRenderMesh()}'s arrays sees the new values.
 */
public final class MeshRebuildPipeline {

    private static final int[] NO_SOUP_INDICES = new int[0];
    private static final Runnable NOTHING = () -> { };

    private final NativeModel model;
    private final EditableMesh mesh;
    private final MeshChangeNotifier listeners;
    private final MeshGpuState gpu;

    private RenderMesh renderMesh;
    private MeshTopology topology;
    private CendaMesh derived;
    private boolean drawBatchesDirty = true;

    private int[][] soupMapping;
    private long soupMappingEpoch = -1;

    // Shading stores follow every derivation: before = catch up with the outgoing mesh, after = follow the new one.
    private Runnable beforeDerive = NOTHING;
    private Runnable afterDerive = NOTHING;
    private Runnable partsBaked = NOTHING;

    public MeshRebuildPipeline(NativeModel model, MeshChangeNotifier listeners, MeshGpuState gpu) {
        this.model = model;
        this.mesh = new EditableMesh(model);
        this.listeners = listeners;
        this.gpu = gpu;
        model.onChange(this::publish);
    }

    /** Hooks run around every derivation (the shading stores keep their keys in step with the mesh). */
    public void setDeriveHooks(Runnable before, Runnable after) {
        this.beforeDerive = before != null ? before : NOTHING;
        this.afterDerive = after != null ? after : NOTHING;
    }

    /** Run when the parts were baked, before anything else hears of it. */
    public void setBakeHook(Runnable hook) {
        this.partsBaked = hook != null ? hook : NOTHING;
    }

    // ── An edit's consequences ──────────────────────────────────────────────

    private void publish(Change change) {
        long start = EditCostStats.begin();
        if (change.has(NativeModel.BAKED)) partsBaked.run();
        if (change.has(NativeModel.DERIVED)) {
            derived(change);
        } else if (change.has(NativeModel.MOVED)) {
            EditCostStats.add(Span.MOVE_REFRESH, change.moveNanos());
            beforeDerive.run();
            copyWhole(change);
            gpu.verticesChanged();
            if (change.has(NativeModel.TRIANGLES)) drawBatchesDirty = true;
            afterDerive.run();
            tellRebuilt();
        } else if (change.has(NativeModel.SETTLED)) {
            afterDerive.run();
            EditCostStats.end(Span.DRAG_COMMIT, start);
        }
        if (EditCostStats.isEnabled() && change.has(NativeModel.BAKED)) {
            EditCostStats.add(Span.IMPORT_SOUP, change.importNanos());
            EditCostStats.add(Span.REBUILD_COMBINED, change.bakeNanos() + change.importNanos() + change.renderNanos()
                + change.topologyNanos() + System.nanoTime() - start);
        }
    }

    private void derived(Change change) {
        long start = EditCostStats.begin();
        beforeDerive.run();
        derived = model.derived();
        RenderMeshBuilder.logTriangulationFallbacks(derived);
        RenderMeshBuilder.Derivation copies = RenderMeshBuilder.derivationOf(derived);
        renderMesh = copies.renderMesh();
        topology = copies.topology();
        if (change.has(NativeModel.STRUCTURE)) {
            gpu.structureChanged();
        } else {
            gpu.verticesChanged();
        }
        if (change.has(NativeModel.TRIANGLES)) drawBatchesDirty = true;
        afterDerive.run();
        tellRebuilt();
        if (EditCostStats.isEnabled()) {
            EditCostStats.add(Span.RENDER_MESH, change.renderNanos());
            EditCostStats.add(Span.TOPOLOGY, change.topologyNanos());
            EditCostStats.add(Span.DERIVE, change.renderNanos() + change.topologyNanos() + System.nanoTime() - start);
        }
    }

    private void tellRebuilt() {
        long start = EditCostStats.begin();
        listeners.notifyTopologyRebuilt(topology);
        listeners.notifyGeometryRebuilt();
        EditCostStats.end(Span.OVERLAY_REBUILD, start);
    }

    private void copyWhole(Change change) {
        copy(CendaMesh.A_CORNER_POSITIONS, renderMesh.vertices(), 0, renderMesh.vertices().length);
        if (change.has(NativeModel.UVS)) copy(CendaMesh.A_CORNER_UVS, renderMesh.texCoords(), 0, renderMesh.texCoords().length);
        copyTriangles(change);
    }

    private void copyTriangles(Change change) {
        if (!change.has(NativeModel.TRIANGLES)) return;
        MemorySegment.copy(derived.view(CendaMesh.A_TRI_INDICES), ValueLayout.JAVA_INT, 0, renderMesh.indices(), 0,
            renderMesh.indices().length);
    }

    private void copy(int array, float[] to, int first, int count) {
        MemorySegment.copy(derived.view(array), ValueLayout.JAVA_FLOAT, first * 4L, to, first, count);
    }

    // ── Dragging ────────────────────────────────────────────────────────────

    /**
     * A drag frame: moves vertices, and what is derived follows at a cost that depends on the faces they touch. Listeners
     * hear of all of them at once; when a face was cut into other triangles by it, also that the geometry is new. Ids that
     * do not exist are skipped. End the drag with {@link #commitPositions()}.
     *
     * @param positions {@code x, y, z} per id
     */
    public void moveVertices(int[] vertexIds, float[] positions) {
        if (vertexIds == null || positions == null || vertexIds.length == 0) return;
        int n = Math.min(vertexIds.length, positions.length / 3);
        apply(model.moveVertices(vertexIds, positions, n), vertexIds, positions, n);
        if (listeners.getListenerCount() == 0) return;
        int[][] corners = new int[n][];
        for (int i = 0; i < n; i++) corners[i] = cornersOf(vertexIds[i]);
        listeners.notifyVertexPositionsChanged(n == vertexIds.length ? vertexIds : Arrays.copyOf(vertexIds, n), positions,
            corners);
        tellRetriangulated();
    }

    /** {@link #moveVertices} for the vertex at a render corner; false when there is none. */
    public boolean moveCorner(int corner, Vector3f position) {
        int vertex = vertexAt(corner);
        if (vertex < 0) return false;
        int[] ids = {vertex};
        float[] xyz = {position.x, position.y, position.z};
        apply(model.moveVertices(ids, xyz, 1), ids, xyz, 1);
        if (listeners.getListenerCount() > 0) listeners.notifyVertexPositionChanged(vertex, position, cornersOf(vertex));
        tellRetriangulated();
        return true;
    }

    private boolean retriangulated;

    private void apply(Change change, int[] vertexIds, float[] xyz, int n) {
        EditCostStats.add(Span.MOVE_REFRESH, change.moveNanos());
        retriangulated = change.has(NativeModel.TRIANGLES);
        if (change.has(NativeModel.STALE)) {
            // Nothing derived follows (a load is under way): only the corners, until the commit.
            for (int i = 0; i < n; i++) {
                for (int corner : cornersOf(vertexIds[i])) {
                    System.arraycopy(xyz, i * 3, renderMesh.vertices(), corner * 3, 3);
                }
            }
            gpu.positionsChanged();
        } else if (change.has(NativeModel.MOVED)) {
            boolean uvs = change.has(NativeModel.UVS);
            int[] spans = change.spans();
            for (int s = 0; s < spans.length; s += 2) {
                copy(CendaMesh.A_CORNER_POSITIONS, renderMesh.vertices(), spans[s] * 3, spans[s + 1] * 3);
                if (uvs) copy(CendaMesh.A_CORNER_UVS, renderMesh.texCoords(), spans[s] * 2, spans[s + 1] * 2);
            }
            copyTriangles(change);
            gpu.cornersChanged(spans, uvs);
            if (retriangulated) drawBatchesDirty = true;
        }
    }

    /** The overlays' updates while dragging only cover positions; new triangles need everything. */
    private void tellRetriangulated() {
        if (retriangulated) tellRebuilt();
        retriangulated = false;
    }

    /**
     * Ends a drag. The derived mesh already holds it, so only the shading catches up; moves it could not follow are derived
     * now.
     */
    public void commitPositions() {
        model.commit();
    }

    // ── What there is ───────────────────────────────────────────────────────

    /** The authoritative mesh (empty before any load). */
    public EditableMesh getEditableMesh() {
        return mesh;
    }

    /** The render mesh from the most recent derivation, or null before it. */
    public RenderMesh getLastRenderMesh() {
        return renderMesh;
    }

    /** The topology from the most recent derivation; null before it and for an empty mesh. */
    public MeshTopology getTopology() {
        return topology;
    }

    /** True while moves refresh the derived mesh in place (diagnostics and tests). */
    public boolean isDerivationLive() {
        return model.isLive();
    }

    /** The vertex at a render corner, or -1. */
    public int vertexAt(int corner) {
        return renderMesh == null || corner < 0 || corner >= renderMesh.cornerToVertexId().length ? -1
            : renderMesh.cornerToVertexId()[corner];
    }

    /** The render corners of a vertex. */
    public int[] cornersOf(int vertex) {
        return renderMesh == null || vertex < 0 || vertex >= renderMesh.vertexIdToCorners().length ? NO_SOUP_INDICES
            : renderMesh.vertexIdToCorners()[vertex].clone();
    }

    /**
     * All vertices of the baked parts ({@code MeshRange}'s numbers) that were welded into the vertex at a render corner: one
     * on a seam comes from several parts. Empty without an import, and for a vertex made since.
     */
    public int[] cornerToSoupIndices(int cornerIndex) {
        if (soupMappingEpoch != model.facesEpoch()) {
            soupMappingEpoch = model.facesEpoch();
            soupMapping = MeshImporter.soupMapping(model);
        }
        int vertex = vertexAt(cornerIndex);
        return soupMapping == null || vertex < 0 || vertex >= soupMapping.length ? NO_SOUP_INDICES : soupMapping[vertex];
    }

    // ── Draw batches ────────────────────────────────────────────────────────

    /** The material-sorted index buffer is stale (a face's material changed). */
    public void markDrawBatchesDirty() {
        drawBatchesDirty = true;
    }

    public boolean isDrawBatchesDirty() {
        return drawBatchesDirty;
    }

    /** Clear the dirty flag after batches are rebuilt. */
    public void clearDrawBatchesDirty() {
        drawBatchesDirty = false;
    }
}
