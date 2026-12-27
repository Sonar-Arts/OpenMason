package com.openmason.engine.modeling.editable.ops;

import com.openmason.engine.modeling.core.NativeModel;
import com.openmason.engine.modeling.editable.EditableMesh;

/** One shared vertex on an edge, in the loop of every face there. Authored UVs are interpolated. */
public final class SubdivideEdgeOp {

    /** @param affectedFaceIds faces whose loops now include the new vertex */
    public record Result(int newVertexId, int[] affectedFaceIds) {
    }

    private SubdivideEdgeOp() {
    }

    /**
     * @param t where along a to b, kept off the ends
     * @return null if (vA, vB) is not an edge of any face
     */
    public static Result apply(EditableMesh mesh, int vA, int vB, float t) {
        NativeModel m = mesh.nativeModel();
        int vertex = m.subdivideEdge(vA, vB, t, false);
        return vertex == NativeModel.NONE ? null : new Result(vertex, m.results());
    }
}
