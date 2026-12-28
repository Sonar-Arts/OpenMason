package com.openmason.main.systems.services.commands;

import com.openmason.engine.modeling.EditableModel;
import com.openmason.engine.modeling.editable.EditableMeshSnapshot;

/**
 * Tool-side handle on the engine's exact mesh snapshot
 * ({@link EditableMeshSnapshot}) for snapshot-based undo/redo.
 *
 * <p>Capture and restore are exact: the authoritative editable mesh, its parts
 * and the per-face texture mappings and materials, and restoring never
 * re-welds — coincident vertices stay distinct across an undo.
 *
 * @param snapshot The captured engine snapshot
 */
public record MeshSnapshot(EditableMeshSnapshot snapshot) {

    /**
     * Capture the current state of an EditableModel.
     *
     * @param gmr The renderer to snapshot
     * @return An independent snapshot of all mesh + face texture state
     */
    public static MeshSnapshot capture(EditableModel gmr) {
        return new MeshSnapshot(gmr.captureSnapshot());
    }

    /** Restores everything this snapshot holds, exactly. */
    public void restore(EditableModel gmr) {
        gmr.restoreSnapshot(snapshot);
    }

    /**
     * One end of an undo step: back to this snapshot from the other one. Parts moved after the step stay where they are.
     *
     * @param gmr   The model to restore into
     * @param since The other end of the step
     */
    public void restore(EditableModel gmr, MeshSnapshot since) {
        gmr.restoreSnapshot(snapshot, since.snapshot);
    }
}
