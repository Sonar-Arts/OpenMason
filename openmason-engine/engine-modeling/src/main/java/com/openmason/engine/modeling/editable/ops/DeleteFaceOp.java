package com.openmason.engine.modeling.editable.ops;

import com.openmason.engine.modeling.editable.EditableMesh;

/** Deletes a face and leaves its vertices. Its texture mapping is the caller's to remove. */
public final class DeleteFaceOp {

    private DeleteFaceOp() {
    }

    /** @return true if the face existed and was removed */
    public static boolean apply(EditableMesh mesh, int faceId) {
        return mesh.removeFace(faceId);
    }
}
