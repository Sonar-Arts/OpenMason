package com.openmason.engine.modeling.editable.ops;

import com.openmason.engine.modeling.core.NativeModel;
import com.openmason.engine.modeling.editable.EditableMesh;

import java.util.Arrays;

/**
 * Makes faces share one vertex in place of several (dropping a vertex onto another). Edges between them collapse; a face
 * without area by that is removed. Positions stay as they are, and the merged vertices stay as orphans.
 */
public final class MergeVerticesOp {

    /** @param droppedFaceIds faces that went; their texture mappings are the caller's to remove */
    public record Result(int keptVertexId, int[] rewrittenFaceIds, int[] droppedFaceIds) {
    }

    private MergeVerticesOp() {
    }

    /** @return null if the inputs are invalid or there is nothing to merge */
    public static Result apply(EditableMesh mesh, int keepVertexId, int[] mergedVertexIds) {
        NativeModel m = mesh.nativeModel();
        if (m.mergeVertices(keepVertexId, mergedVertexIds, false) == 0) return null;
        int[] r = m.results();
        return new Result(keepVertexId, Arrays.copyOfRange(r, 1, 1 + r[0]), Arrays.copyOfRange(r, 1 + r[0], r.length));
    }
}
