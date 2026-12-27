package com.openmason.engine.modeling.editable;

/**
 * One polygon of an {@link EditableMesh} as it was when it was read; ask the mesh again after an edit.
 *
 * <p>The loop's order is the winding: counter-clockwise seen from outside. A face may have UVs of its own (imported ones that
 * no rectangle of a texture gives, like a sphere's); a face without gets projected ones when the render mesh is derived.
 */
public final class EditableFace {

    private final int faceId;
    private final int[] vertexLoop;
    private final float[] cornerUVs;

    EditableFace(int faceId, int[] vertexLoop, float[] cornerUVs) {
        this.faceId = faceId;
        this.vertexLoop = vertexLoop;
        this.cornerUVs = cornerUVs;
    }

    /** Stable face identifier (survives edits; materials and UV regions key off it). */
    public int faceId() {
        return faceId;
    }

    /** Number of vertices in the loop. */
    public int loopLength() {
        return vertexLoop.length;
    }

    /** Vertex id at loop position {@code i} (no wrap-around). */
    public int vertexAt(int i) {
        return vertexLoop[i];
    }

    /** Copy of the ordered vertex loop. */
    public int[] loop() {
        return vertexLoop.clone();
    }

    /** @return position of {@code vertexId} in the loop, or -1 if absent */
    public int indexOf(int vertexId) {
        for (int i = 0; i < vertexLoop.length; i++) {
            if (vertexLoop[i] == vertexId) return i;
        }
        return -1;
    }

    /** @return true if the loop contains {@code vertexId} */
    public boolean containsVertex(int vertexId) {
        return indexOf(vertexId) >= 0;
    }

    /** @return true if this face carries authored per-corner UVs */
    public boolean hasAuthoredUVs() {
        return cornerUVs != null;
    }

    /** Copy of the authored UVs (u, v per corner in loop order), or {@code null}. */
    public float[] cornerUVs() {
        return cornerUVs != null ? cornerUVs.clone() : null;
    }
}
