package com.openmason.engine.rig;

import com.openmason.engine.abi.RigAbi;

import java.lang.foreign.MemorySegment;
import java.lang.ref.Cleaner;

/**
 * Local poses of one {@link Rig} that a {@link PoseProgram} works on ({@code cr_poses}), all at rest at first. Belongs to one thread
 * at a time. Freed by {@link #close()} or, as a backstop, when unreachable.
 */
public final class PoseWorkspace implements AutoCloseable {

    private static final Cleaner CLEANER = Cleaner.create();

    private static final class State implements Runnable {
        volatile MemorySegment handle;

        State(MemorySegment handle) {
            this.handle = handle;
        }

        @Override
        public void run() {
            MemorySegment h = handle;
            handle = null;
            if (h != null) RigAbi.cr_poses_destroy(h);
        }
    }

    private final Rig rig;
    private final State state;
    private final Cleaner.Cleanable cleanable;

    /** {@code slots} (1..1024) rest poses of {@code rig}. */
    public static PoseWorkspace create(Rig rig, int slots) {
        MemorySegment made = RigAbi.cr_poses_create(rig.handle(), slots);
        if (made.equals(MemorySegment.NULL)) throw new IllegalArgumentException("cr_poses_create: " + CendaRig.lastError());
        return new PoseWorkspace(rig, made);
    }

    private PoseWorkspace(Rig rig, MemorySegment handle) {
        this.rig = rig;
        this.state = new State(handle);
        this.cleanable = CLEANER.register(this, state);
    }

    public Rig rig() {
        return rig;
    }

    MemorySegment handle() {
        MemorySegment h = state.handle;
        if (h == null) throw new IllegalStateException("pose workspace closed");
        return h;
    }

    @Override
    public void close() {
        cleanable.clean();
    }
}
