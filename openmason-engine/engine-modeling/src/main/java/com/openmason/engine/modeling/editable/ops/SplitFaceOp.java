package com.openmason.engine.modeling.editable.ops;

import com.openmason.engine.modeling.core.NativeModel;
import com.openmason.engine.modeling.editable.EditableMesh;

import java.util.ArrayList;
import java.util.List;

/**
 * An edge between two existing vertices, across every face that has both and not as neighbours. The half from the first
 * vertex to the second keeps the face's id.
 */
public final class SplitFaceOp {

    /**
     * @param uvT          where the edge lies across the face: the parent has the texture up to it, the new face the rest
     * @param uvHorizontal whether that divides the texture along U (else V)
     */
    public record Split(int parentFaceId, int newFaceId, float uvT, boolean uvHorizontal) {
    }

    private SplitFaceOp() {
    }

    /** @return Splits performed (empty if no face had both vertices non-adjacent) */
    public static List<Split> apply(EditableMesh mesh, int vA, int vB) {
        NativeModel m = mesh.nativeModel();
        int count = m.splitFaces(vA, vB, false);
        int[] r = m.results();
        List<Split> splits = new ArrayList<>(count);
        for (int i = 0; i < count * 4; i += 4) {
            splits.add(new Split(r[i], r[i + 1], Float.intBitsToFloat(r[i + 2]), r[i + 3] != 0));
        }
        return splits;
    }
}
