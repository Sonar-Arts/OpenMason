package com.openmason.engine.modeling.editable;

import com.openmason.engine.modeling.core.NativeModel;
import com.openmason.engine.modeling.shading.ModelShading;

/**
 * What an undo step goes back to: the mesh with its texture mappings and materials, where its vertices came from, and the
 * shading (null = not captured). Restoring is exact; nothing is welded again, so two vertices dragged onto each other stay
 * two. The parts' geometry is not in it.
 */
public record EditableMeshSnapshot(NativeModel.Snapshot model, ModelShading.Snapshot shading) {

    /** Same content: nothing happened between the two. */
    public boolean contentEquals(EditableMeshSnapshot other) {
        return other == this || other != null && model.sameAs(other.model) && sameShading(shading, other.shading);
    }

    private static boolean sameShading(ModelShading.Snapshot a, ModelShading.Snapshot b) {
        return a == null ? b == null || b.isEmpty() : a.contentEquals(b);
    }
}
