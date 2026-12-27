package com.openmason.engine.modeling.editable;

import com.openmason.engine.modeling.core.NativeModel;
import org.joml.Vector3f;

import java.util.Arrays;
import java.util.Collection;
import java.util.Collections;
import java.util.LinkedHashMap;
import java.util.Map;

/**
 * The authoritative mesh: shared vertices, and faces as ordered loops of vertex ids whose order is the winding. A view of
 * the native model document ({@link NativeModel}), either of its own or of an
 * {@link com.openmason.engine.modeling.EditableModel}'s. The render mesh is derived from it ({@link RenderMeshBuilder}).
 *
 * <ul>
 *   <li>Vertex ids are stable; a vertex no face uses any more stays.</li>
 *   <li>Face ids are stable and never handed out again (materials and UV regions go by them): deleting a face leaves a
 *       gap.</li>
 *   <li>One face id is one simple polygon: 3 vertices or more, all there, none twice.</li>
 * </ul>
 *
 * <p>The methods that change it here are raw building: a model that owns the mesh is not told. Not thread-safe.
 */
public final class EditableMesh {

    private final NativeModel model;

    // Copies of what was last read, and the epoch they are from.
    private float[] positions = {};
    private long positionsEpoch = -1;
    private Map<Integer, EditableFace> faces = Map.of();
    private long facesEpoch = -1;

    public EditableMesh() {
        this(new NativeModel(true));
    }

    /** The mesh of a model document. */
    public EditableMesh(NativeModel model) {
        this.model = model;
    }

    /** The document behind this view. */
    public NativeModel nativeModel() {
        return model;
    }

    private float[] positions() {
        if (positionsEpoch != model.positionsEpoch()) {
            positionsEpoch = model.positionsEpoch();
            positions = model.floats(NativeModel.POSITIONS);
        }
        return positions;
    }

    private Map<Integer, EditableFace> facesById() {
        if (facesEpoch != model.facesEpoch()) {
            facesEpoch = model.facesEpoch();
            int[] ids = model.ints(NativeModel.FACE_IDS);
            int[] offsets = model.ints(NativeModel.LOOP_OFFSETS);
            int[] loops = model.ints(NativeModel.LOOP_VERTICES);
            int[] authored = model.ints(NativeModel.FACE_AUTHORED);
            float[] uvs = model.floats(NativeModel.LOOP_UVS);
            faces = LinkedHashMap.newLinkedHashMap(ids.length);
            for (int f = 0; f < ids.length; f++) {
                int from = offsets[f];
                int to = offsets[f + 1];
                faces.put(ids[f], new EditableFace(ids[f], Arrays.copyOfRange(loops, from, to),
                    authored[f] != 0 ? Arrays.copyOfRange(uvs, from * 2, to * 2) : null));
            }
        }
        return faces;
    }

    // ── Vertices ────────────────────────────────────────────────────────────

    /** Adds a vertex, also where there is one already. @return its id */
    public int addVertex(Vector3f position) {
        return model.addVertices(position.x, position.y, position.z);
    }

    /** Copy of the position of vertex {@code vertexId}. */
    public Vector3f position(int vertexId) {
        Vector3f p = new Vector3f();
        position(vertexId, p);
        return p;
    }

    /** Write {@code vertexId}'s position into {@code dest} (no allocation). */
    public void position(int vertexId, Vector3f dest) {
        float[] p = positions();
        dest.set(p[vertexId * 3], p[vertexId * 3 + 1], p[vertexId * 3 + 2]);
    }

    /** Every position: {@code x, y, z} per vertex id. */
    public float[] positionsCopy() {
        return positions().clone();
    }

    /** Move vertex {@code vertexId}; affects every face referencing it. */
    public void setPosition(int vertexId, Vector3f position) {
        model.setPositions(new int[] {vertexId}, new float[] {position.x, position.y, position.z});
    }

    /** Number of vertices ever added (orphans included). */
    public int vertexCount() {
        return positions().length / 3;
    }

    /** @return true if {@code vertexId} identifies an existing vertex */
    public boolean isValidVertex(int vertexId) {
        return vertexId >= 0 && vertexId < vertexCount();
    }

    // ── Faces ───────────────────────────────────────────────────────────────

    /**
     * Add a face over these vertices in this order.
     *
     * @return the newly allocated face id
     * @throws IllegalArgumentException if the loop is no simple polygon
     */
    public int addFace(int[] vertexLoop) {
        return addFace(vertexLoop, null);
    }

    /** {@link #addFace(int[])} with authored UVs, u, v per corner (null = projected when derived). */
    public int addFace(int[] vertexLoop, float[] cornerUVs) {
        checkUVs(vertexLoop, cornerUVs);
        return model.addFace(-1, vertexLoop, cornerUVs);
    }

    /** {@link #addFace(int[])} with an id of the caller's (files keep theirs), which must be free. */
    public void addFaceWithId(int faceId, int[] vertexLoop) {
        addFaceWithId(faceId, vertexLoop, null);
    }

    public void addFaceWithId(int faceId, int[] vertexLoop, float[] cornerUVs) {
        if (faceId < 0) {
            throw new IllegalArgumentException("Face id must be >= 0: " + faceId);
        }
        checkUVs(vertexLoop, cornerUVs);
        model.addFace(faceId, vertexLoop, cornerUVs);
    }

    /** Gives a face another loop; its authored UVs go. */
    public void replaceFaceLoop(int faceId, int[] vertexLoop) {
        replaceFaceLoop(faceId, vertexLoop, null);
    }

    /** Gives a face another loop and authored UVs to match (null drops them). */
    public void replaceFaceLoop(int faceId, int[] vertexLoop, float[] cornerUVs) {
        checkUVs(vertexLoop, cornerUVs);
        model.setLoop(faceId, vertexLoop, cornerUVs);
    }

    private static void checkUVs(int[] loop, float[] cornerUVs) {
        if (cornerUVs != null && (loop == null || cornerUVs.length != loop.length * 2)) {
            throw new IllegalArgumentException("cornerUVs length " + cornerUVs.length
                + " does not match loop length " + (loop == null ? 0 : loop.length));
        }
    }

    /** @return the face as it is now, or {@code null} if deleted / never existed */
    public EditableFace face(int faceId) {
        return facesById().get(faceId);
    }

    /** Removes a face; its vertices stay. @return true if the face existed */
    public boolean removeFace(int faceId) {
        return model.deleteFace(faceId, false);
    }

    /** The faces as they are now, in the order they were added. */
    public Collection<EditableFace> faces() {
        return Collections.unmodifiableCollection(facesById().values());
    }

    /** Number of live faces. */
    public int faceCount() {
        return facesById().size();
    }

    /** Exclusive upper bound on face ids ever allocated (sparse arrays size off this). */
    public int faceIdUpperBound() {
        return model.faceIdBound();
    }

    // ── Copies ──────────────────────────────────────────────────────────────

    /** An independent mesh with the same vertices, faces and ids. */
    public EditableMesh deepCopy() {
        EditableMesh copy = new EditableMesh();
        copy.model.copyMesh(model);
        return copy;
    }

    /** Same positions, face ids, loops and authored UVs, exactly; the next free id does not count. */
    public boolean contentEquals(EditableMesh other) {
        return other == this || other != null && model.sameMesh(other.model);
    }
}
