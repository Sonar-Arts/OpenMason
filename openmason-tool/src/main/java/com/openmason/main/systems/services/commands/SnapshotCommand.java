package com.openmason.main.systems.services.commands;

import com.openmason.engine.modeling.EditableModel;

/**
 * Snapshot-based command for topology-changing operations.
 *
 * <p>Captures the full mesh state before and after an operation.
 * Used for topology-changing operations and the MCP snapshot undo path.
 *
 * <p>Not mergeable — each topology change is a discrete step.
 */
public final class SnapshotCommand implements ModelCommand {

    private final MeshSnapshot before;
    private final MeshSnapshot after;
    private final String description;
    private final EditableModel gmr;
    private final RendererSynchronizer synchronizer;

    private SnapshotCommand(MeshSnapshot before,
                            MeshSnapshot after,
                            String description,
                            EditableModel gmr,
                            RendererSynchronizer synchronizer) {
        this.before = before;
        this.after = after;
        this.description = description;
        this.gmr = gmr;
        this.synchronizer = synchronizer;
    }

    @Override
    public void execute() {
        after.restore(gmr, before);
        synchronizer.synchronize();
    }

    @Override
    public void undo() {
        before.restore(gmr, after);
        synchronizer.synchronize();
    }

    @Override
    public String getDescription() {
        return description;
    }

    @Override
    public boolean canMergeWith(ModelCommand other) {
        return false;
    }

    @Override
    public ModelCommand mergeWith(ModelCommand other) {
        throw new UnsupportedOperationException("SnapshotCommand is not mergeable");
    }

    // ── Factory methods ─────────────────────────────────────────────────

    /**
     * Generic factory for arbitrary mesh mutations — used by the MCP services
     * which expose a wide variety of part/face/geometry ops that all reduce to
     * "snapshot before, run mutation, snapshot after".
     */
    public static SnapshotCommand custom(String description,
                                          MeshSnapshot before, MeshSnapshot after,
                                          EditableModel gmr, RendererSynchronizer sync) {
        return new SnapshotCommand(before, after, description, gmr, sync);
    }
}
