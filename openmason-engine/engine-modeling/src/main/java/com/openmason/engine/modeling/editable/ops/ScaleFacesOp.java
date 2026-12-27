package com.openmason.engine.modeling.editable.ops;

import com.openmason.engine.modeling.core.NativeModel;
import com.openmason.engine.modeling.editable.EditableMesh;
import org.joml.Vector3f;

/** Scales the vertices of faces about a pivot; faces that share them are pulled along. */
public final class ScaleFacesOp {

    public record Result(int[] movedVertexIds) {
    }

    private ScaleFacesOp() {
    }

    /**
     * @param pivot null = the faces' centre by area
     * @return null if no valid faces were given
     */
    public static Result apply(EditableMesh mesh, int[] faceIds, float factor, Vector3f pivot) {
        NativeModel m = mesh.nativeModel();
        return m.scaleFaces(faceIds, factor, pivot, false) == 0 ? null : new Result(m.results());
    }
}
