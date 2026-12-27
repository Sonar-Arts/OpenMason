package com.openmason.engine.modeling.editable.ops;

import com.openmason.engine.modeling.core.NativeModel;
import com.openmason.engine.modeling.editable.EditableMesh;

import java.util.List;

/** Each face moved {@code offset} along its own normal, joined to its old outline by quads. The face keeps its id there; the quads are new faces, and their texture is the caller's to give. */
public final class ExtrudeFacesOp {

    /**
     * @param sideFaceIds  the new quads, one per edge
     * @param capVertexIds the new vertices, in the face's loop order
     */
    public record FaceResult(int faceId, int[] sideFaceIds, int[] capVertexIds) {
    }

    private ExtrudeFacesOp() {
    }

    /** @return one per face; unknown ones and ones without area are left out */
    public static List<FaceResult> apply(EditableMesh mesh, int[] faceIds, float offset) {
        NativeModel m = mesh.nativeModel();
        m.extrudeFaces(faceIds, offset, false);
        return Rings.read(m.results(), FaceResult::new);
    }
}
