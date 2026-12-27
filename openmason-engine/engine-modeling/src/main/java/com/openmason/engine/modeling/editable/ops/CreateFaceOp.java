package com.openmason.engine.modeling.editable.ops;

import com.openmason.engine.modeling.editable.EditableMesh;

/** A face over existing vertices; their order is its winding. Concave ones are fine. */
public final class CreateFaceOp {

    private CreateFaceOp() {
    }

    /** @return the new face id, or -1 if the vertices are no simple polygon */
    public static int apply(EditableMesh mesh, int[] vertexIds) {
        return mesh.nativeModel().createFace(vertexIds, 0, false);
    }
}
