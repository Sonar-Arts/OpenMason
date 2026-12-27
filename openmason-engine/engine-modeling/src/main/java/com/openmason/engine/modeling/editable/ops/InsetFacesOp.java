package com.openmason.engine.modeling.editable.ops;

import com.openmason.engine.modeling.core.NativeModel;
import com.openmason.engine.modeling.editable.EditableMesh;

import java.util.List;

/** A smaller polygon inside each face, joined to its outline by quads; all borders {@code amount} wide, which must be > 0. The face keeps its id there; the quads are new faces, and their texture is the caller's to give. */
public final class InsetFacesOp {

    /**
     * @param borderFaceIds  the new quads, one per edge
     * @param innerVertexIds the new vertices, in the face's loop order
     */
    public record FaceResult(int faceId, int[] borderFaceIds, int[] innerVertexIds) {
    }

    private InsetFacesOp() {
    }

    /** @return one per face; unknown ones and ones without area are left out */
    public static List<FaceResult> apply(EditableMesh mesh, int[] faceIds, float amount) {
        NativeModel m = mesh.nativeModel();
        m.insetFaces(faceIds, amount, false);
        return Rings.read(m.results(), FaceResult::new);
    }
}
