package com.openmason.engine.modeling.topology;

import com.openmason.engine.modeling.editable.CendaMesh;
import org.joml.Vector3f;

import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;
import java.util.ArrayList;
import java.util.Collections;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Set;

/**
 * How the faces, edges and vertices of a derived mesh hang together: a view of the native topology
 * ({@code cenda/model_mesh.h}; the walks are {@code med_edge_loop} ... in {@code mason/model_edit.h}).
 *
 * <p>It holds on to its mesh, so it stays as it is when an edit derives another one. While vertices move, the mesh is
 * refreshed in place: normals, centroids, areas and dihedral angles are always the current ones, and the rest cannot
 * change by that. Vertices here are the mesh's (unique) ones; faces go by id, with nothing at the gaps.
 */
public final class MeshTopology {

    private static final ValueLayout.OfFloat F32 = ValueLayout.JAVA_FLOAT;

    private final CendaMesh mesh;
    private final CendaMesh.Info info;
    private final MeshEdge[] edges;
    private final MeshFace[] faces;
    // Rows: values[offsets[r] .. offsets[r + 1])
    private final int[] vertexEdgeOffsets, vertexEdges, vertexFaceOffsets, vertexFaces, nearOffsets, near, nearEdges;
    private final int[] cornerVertices, triangleFaces, edgeKinds;
    private int[] vertexCornerOffsets, vertexCorners;
    private List<Set<Integer>> islands;

    private MeshTopology(CendaMesh mesh) {
        this.mesh = mesh;
        info = mesh.info();
        vertexEdgeOffsets = mesh.ints(CendaMesh.A_VERTEX_EDGE_OFFSETS);
        vertexEdges = mesh.ints(CendaMesh.A_VERTEX_EDGES);
        vertexFaceOffsets = mesh.ints(CendaMesh.A_VERTEX_FACE_OFFSETS);
        vertexFaces = mesh.ints(CendaMesh.A_VERTEX_FACES);
        nearOffsets = mesh.ints(CendaMesh.A_FACE_ADJ_OFFSETS);
        near = mesh.ints(CendaMesh.A_FACE_ADJ);
        nearEdges = mesh.ints(CendaMesh.A_FACE_ADJ_EDGES);
        cornerVertices = mesh.ints(CendaMesh.A_LOOP_VERTICES);
        edgeKinds = mesh.ints(CendaMesh.A_EDGE_KIND);
        triangleFaces = mesh.has(CendaMesh.A_TRI_FACE_IDS) ? mesh.ints(CendaMesh.A_TRI_FACE_IDS) : new int[0];

        int[] ends = mesh.ints(CendaMesh.A_EDGE_VERTICES);
        int[][] edgeFaces = mesh.csr(CendaMesh.A_EDGE_FACE_OFFSETS, CendaMesh.A_EDGE_FACES);
        edges = new MeshEdge[edgeFaces.length];
        for (int e = 0; e < edges.length; e++) edges[e] = new MeshEdge(e, ends[2 * e], ends[2 * e + 1], edgeFaces[e]);

        int[] ids = mesh.ints(CendaMesh.A_FACE_IDS);
        int[][] loops = mesh.csr(CendaMesh.A_LOOP_OFFSETS, CendaMesh.A_LOOP_VERTICES);
        int[][] loopEdges = mesh.csr(CendaMesh.A_LOOP_OFFSETS, CendaMesh.A_CORNER_EDGES);
        faces = new MeshFace[info.faceIdUpperBound()];
        for (int f = 0; f < ids.length; f++) faces[ids[f]] = new MeshFace(ids[f], loops[f], loopEdges[f]);
    }

    /** The topology of a mesh derived with it, or null when it has no faces. */
    public static MeshTopology of(CendaMesh mesh) {
        return mesh == null || mesh.info().faceCount() == 0 ? null : new MeshTopology(mesh);
    }

    private static List<Integer> row(int[] offsets, int[] values, int row) {
        if (row < 0 || row + 1 >= offsets.length) return List.of();
        List<Integer> out = new ArrayList<>(offsets[row + 1] - offsets[row]);
        for (int i = offsets[row]; i < offsets[row + 1]; i++) out.add(values[i]);
        return Collections.unmodifiableList(out);
    }

    // ── Edges ──────────────────────────────────────────────────────────────

    /** @return the edge, or null if there is none with this id */
    public MeshEdge getEdge(int edgeId) {
        return edgeId < 0 || edgeId >= edges.length ? null : edges[edgeId];
    }

    /** @return the edge between two vertices (either order), or null */
    public MeshEdge getEdgeByVertices(int v0, int v1) {
        return getEdge(mesh.findEdge(v0, v1));
    }

    public int getEdgeCount() {
        return edges.length;
    }

    /** Radians between the normals of an edge's two faces; NaN unless it has exactly two. */
    public float getDihedralAngle(int edgeId) {
        return getEdge(edgeId) == null ? Float.NaN : mesh.view(CendaMesh.A_EDGE_DIHEDRAL).getAtIndex(F32, edgeId);
    }

    /** @return the edge's kind, or null if there is no such edge */
    public EdgeKind getEdgeKind(int edgeId) {
        return getEdge(edgeId) == null ? null : EdgeKind.values()[edgeKinds[edgeId]];
    }

    public int countEdgesByKind(EdgeKind kind) {
        int count = 0;
        for (int k : edgeKinds) if (k == kind.ordinal()) count++;
        return count;
    }

    public int[] getFacesForEdge(int edgeId) {
        MeshEdge edge = getEdge(edgeId);
        return edge == null ? new int[0] : edge.adjacentFaceIds();
    }

    /** The face across an edge; -1 at a border and where more than two faces meet. */
    public int getOtherFace(int edgeId, int knownFaceId) {
        int[] f = getFacesForEdge(edgeId);
        if (f.length != 2) return -1;
        return f[0] == knownFaceId ? f[1] : f[1] == knownFaceId ? f[0] : -1;
    }

    // ── Faces ──────────────────────────────────────────────────────────────

    /** @return the face, or null at a gap */
    public MeshFace getFace(int faceId) {
        return faceId < 0 || faceId >= faces.length ? null : faces[faceId];
    }

    /** Faces are numbered below this; with gaps there are fewer. */
    public int getFaceCount() {
        return faces.length;
    }

    /** Unit normal, or null when there is no such face. */
    public Vector3f getFaceNormal(int faceId) {
        return vector(CendaMesh.A_FACE_NORMALS, faceId);
    }

    public Vector3f getFaceCentroid(int faceId) {
        return vector(CendaMesh.A_FACE_CENTROIDS, faceId);
    }

    /** NaN outside the ids, 0 at a gap. */
    public float getFaceArea(int faceId) {
        return faceId < 0 || faceId >= faces.length ? Float.NaN
            : mesh.view(CendaMesh.A_FACE_AREAS).getAtIndex(F32, faceId);
    }

    private Vector3f vector(int array, int faceId) {
        if (getFace(faceId) == null) return null;
        MemorySegment v = mesh.view(array);
        long at = faceId * 3L;
        return new Vector3f(v.getAtIndex(F32, at), v.getAtIndex(F32, at + 1), v.getAtIndex(F32, at + 2));
    }

    /** Whether every corner is within {@code tolerance} of the face's plane. */
    public boolean isFacePlanar(int faceId, float tolerance) {
        float bend = mesh.faceBend(faceId);
        return bend >= 0 && bend <= tolerance;
    }

    /** Faces that share an edge with this one. */
    public List<Integer> getAdjacentFaces(int faceId) {
        return row(nearOffsets, near, faceId);
    }

    /** @return an edge two faces share, or null */
    public MeshEdge getSharedEdge(int faceIdA, int faceIdB) {
        int at = getAdjacentFaces(faceIdA).indexOf(faceIdB);
        return at < 0 ? null : edges[nearEdges[nearOffsets[faceIdA] + at]];
    }

    /** The edge {@code step} places on in a face's winding order, or -1. */
    private int stepInFace(int faceId, int edgeId, int step) {
        MeshFace face = getFace(faceId);
        int at = face == null ? -1 : indexOf(face.edgeIds(), edgeId);
        return at < 0 ? -1 : face.edgeIds()[Math.floorMod(at + step, face.edgeIds().length)];
    }

    private static int indexOf(int[] values, int value) {
        for (int i = 0; i < values.length; i++) if (values[i] == value) return i;
        return -1;
    }

    public int getNextEdgeInFace(int faceId, int edgeId) {
        return stepInFace(faceId, edgeId, 1);
    }

    public int getPrevEdgeInFace(int faceId, int edgeId) {
        return stepInFace(faceId, edgeId, -1);
    }

    /** The edge across a quad; -1 in any other face. */
    public int getOppositeEdge(int faceId, int edgeId) {
        MeshFace face = getFace(faceId);
        return face == null || face.vertexCount() != 4 ? -1 : stepInFace(faceId, edgeId, 2);
    }

    /** An edge's vertices in the order the face winds past them, or null when it is not the face's. */
    public int[] getDirectedVertices(int faceId, int edgeId) {
        MeshFace face = getFace(faceId);
        int at = face == null ? -1 : indexOf(face.edgeIds(), edgeId);
        if (at < 0) return null;
        int[] v = face.vertexIndices();
        return new int[] {v[at], v[(at + 1) % v.length]};
    }

    // ── Walks ──────────────────────────────────────────────────────────────

    /** Edges across quads from this one, both ways; from it round when the loop closes. */
    public List<Integer> traceEdgeLoop(int startEdgeId) {
        return mesh.walk(CendaMesh.Walk.EDGE_LOOP, startEdgeId, 0);
    }

    /** Edges beside this one through quads, both ways. */
    public List<Integer> traceEdgeRing(int startEdgeId) {
        return mesh.walk(CendaMesh.Walk.EDGE_RING, startEdgeId, 0);
    }

    /** Quads in a row through this one, across the given edge and the one opposite. Empty for a face that is no quad. */
    public List<Integer> traceFaceLoop(int startFaceId, int directionEdgeId) {
        return mesh.walk(CendaMesh.Walk.FACE_LOOP, startFaceId, directionEdgeId);
    }

    /** Vertices around a vertex in winding order. */
    public List<Integer> getOrderedVertexRing(int vertex) {
        return mesh.walk(CendaMesh.Walk.VERTEX_RING, vertex, 0);
    }

    /** Vertices along the open border from this one; empty when it is on none. */
    public List<Integer> traceBoundaryFromVertex(int vertex) {
        return mesh.walk(CendaMesh.Walk.BORDER_CHAIN, vertex, 0);
    }

    /** Groups of faces that hang together. A face without neighbours is in none. */
    public List<Set<Integer>> getFaceIslands() {
        if (islands == null) {
            int[] island = new int[faces.length];
            int count = mesh.faceIslands(island);
            List<Set<Integer>> out = new ArrayList<>(count);
            for (int i = 0; i < count; i++) out.add(new LinkedHashSet<>());
            for (int f = 0; f < island.length; f++) if (island[f] >= 0) out.get(island[f]).add(f);
            out.replaceAll(Collections::unmodifiableSet);
            islands = Collections.unmodifiableList(out);
        }
        return islands;
    }

    public int getFaceIslandCount() {
        return getFaceIslands().size();
    }

    /** The island a face is in; empty for none. */
    public Set<Integer> getFaceIslandForFace(int faceId) {
        for (Set<Integer> island : getFaceIslands()) if (island.contains(faceId)) return island;
        return Set.of();
    }

    // ── Vertices ───────────────────────────────────────────────────────────

    public List<Integer> getEdgesForVertex(int vertex) {
        return row(vertexEdgeOffsets, vertexEdges, vertex);
    }

    public List<Integer> getFacesForVertex(int vertex) {
        return row(vertexFaceOffsets, vertexFaces, vertex);
    }

    /** Vertices one edge away. */
    public List<Integer> getConnectedVertices(int vertex) {
        List<Integer> out = new ArrayList<>(getEdgesForVertex(vertex));
        out.replaceAll(e -> edges[e].vertexA() == vertex ? edges[e].vertexB() : edges[e].vertexA());
        return Collections.unmodifiableList(out);
    }

    public boolean areVerticesConnected(int v0, int v1) {
        return getEdgeByVertices(v0, v1) != null;
    }

    /** How many edges meet at a vertex. */
    public int getVertexValence(int vertex) {
        return vertex < 0 || vertex + 1 >= vertexEdgeOffsets.length ? 0
            : vertexEdgeOffsets[vertex + 1] - vertexEdgeOffsets[vertex];
    }

    /** Whether an edge with only one face ends here. */
    public boolean isBoundaryVertex(int vertex) {
        return getEdgesForVertex(vertex).stream().anyMatch(e -> edges[e].adjacentFaceCount() == 1);
    }

    /** Whether two faces meet at every edge here. */
    public boolean isInteriorVertex(int vertex) {
        List<Integer> around = getEdgesForVertex(vertex);
        return !around.isEmpty() && around.stream().allMatch(e -> edges[e].adjacentFaceCount() == 2);
    }

    /** In a mesh of only quads (or only triangles): whether not 4 (or 6) edges meet here. */
    public boolean isPoleVertex(int vertex) {
        int regular = switch (getUniformVerticesPerFace()) {
            case 4 -> 4;
            case 3 -> 6;
            default -> -1;
        };
        return regular >= 0 && getVertexValence(vertex) != regular;
    }

    public int getUniqueVertexCount() {
        return info.vertexCount();
    }

    // ── Shape of the mesh, render indices ──────────────────────────────────

    public boolean isUniformTopology() {
        return info.uniform();
    }

    /** How many vertices every face has, or -1 when they differ. */
    public int getUniformVerticesPerFace() {
        return info.uniform() ? info.firstFaceVertexCount() : -1;
    }

    /** The vertex at a render corner, or -1. */
    public int getUniqueIndexForMeshVertex(int corner) {
        return corner < 0 || corner >= cornerVertices.length ? -1 : cornerVertices[corner];
    }

    /** The render corners of a vertex. */
    public int[] getMeshIndicesForUniqueVertex(int vertex) {
        if (vertexCornerOffsets == null) {
            vertexCornerOffsets = mesh.ints(CendaMesh.A_VERTEX_CORNER_OFFSETS);
            vertexCorners = mesh.ints(CendaMesh.A_VERTEX_CORNERS);
        }
        return vertex < 0 || vertex + 1 >= vertexCornerOffsets.length ? new int[0]
            : java.util.Arrays.copyOfRange(vertexCorners, vertexCornerOffsets[vertex], vertexCornerOffsets[vertex + 1]);
    }

    public int getOriginalFaceIdForTriangle(int triangle) {
        return triangle < 0 || triangle >= triangleFaces.length ? -1 : triangleFaces[triangle];
    }

    public int getTriangleCount() {
        return triangleFaces.length;
    }
}
