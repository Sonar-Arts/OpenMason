package com.openmason.engine.modeling.editable;

import com.openmason.engine.modeling.core.NativeModel;

/**
 * What an undo step goes back to: the native model with its mesh, textures, parts and shading. Restoring is exact;
 * nothing is welded again, so two vertices dragged onto each other stay two.
 */
public record EditableMeshSnapshot(NativeModel.Snapshot model) {

    /** Same content: nothing happened between the two. */
    public boolean contentEquals(EditableMeshSnapshot other) {
        return other == this || other != null && model.sameAs(other.model);
    }
}
