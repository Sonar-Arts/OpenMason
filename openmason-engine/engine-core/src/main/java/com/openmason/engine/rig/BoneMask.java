package com.openmason.engine.rig;

import com.openmason.engine.abi.RigAbi;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.ref.Cleaner;

/**
 * A weight for each joint of a {@link Rig} ({@code cr_mask}): which joints a view shows. A character definition fills it
 * ({@code CharacterDefinition.viewMask}). Freed by {@link #close()} or, as a backstop, when unreachable.
 */
public final class BoneMask implements AutoCloseable {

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
            if (h != null) RigAbi.cr_mask_destroy(h);
        }
    }

    private final Rig rig;
    private final State state;
    private final Cleaner.Cleanable cleanable;

    /** A mask over {@code rig}'s joints, every weight {@code fill}. */
    public static BoneMask create(Rig rig, float fill) {
        MemorySegment made = RigAbi.cr_mask_create(rig.handle(), fill);
        if (made.equals(MemorySegment.NULL)) throw new IllegalArgumentException("cr_mask_create: " + CendaRig.lastError());
        return new BoneMask(rig, made);
    }

    private BoneMask(Rig rig, MemorySegment handle) {
        this.rig = rig;
        this.state = new State(handle);
        this.cleanable = CLEANER.register(this, state);
    }

    public Rig rig() {
        return rig;
    }

    MemorySegment handle() {
        MemorySegment h = state.handle;
        if (h == null) throw new IllegalStateException("bone mask closed");
        return h;
    }

    /** The {@code cr_mask}, for other bindings that take one; never free it. */
    public MemorySegment nativeHandle() {
        return handle();
    }

    /** Every joint's weight. */
    public float[] weights() {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment out = arena.allocate(CendaRig.F32, rig.jointCount());
            if (RigAbi.cr_mask_get(handle(), out) != CendaRig.OK) throw new IllegalStateException(CendaRig.lastError());
            return out.toArray(CendaRig.F32);
        }
    }

    @Override
    public void close() {
        cleanable.clean();
    }
}
