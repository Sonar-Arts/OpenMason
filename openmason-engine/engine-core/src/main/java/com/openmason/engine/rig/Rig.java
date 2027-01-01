package com.openmason.engine.rig;

import com.openmason.engine.abi.RigAbi;
import com.openmason.engine.abi.RigAbi.cr_joint_desc;

import org.joml.Matrix4f;
import org.joml.Vector3fc;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.ref.Cleaner;
import java.util.ArrayList;
import java.util.List;
import java.util.function.Supplier;

/**
 * A native rig ({@code cr_rig}): an immutable joint forest that {@link RigPoser} poses and
 * skin weights refer to by joint index. Thread-safe once created (any number of threads may
 * pose it at once). Freed by {@link #close()} or, as a backstop, when unreachable.
 */
public final class Rig implements AutoCloseable {

    private static final Cleaner CLEANER = Cleaner.create();

    private final int jointCount;
    private volatile List<RigJoint> joints;
    /** Reads the joints of a rig that is part of a model, when they are first asked for. */
    private final Supplier<List<RigJoint>> read;
    private final State state;
    private final Cleaner.Cleanable cleanable;
    private final int headJoint;

    private static final class State implements Runnable {
        volatile MemorySegment handle;

        State(MemorySegment handle) {
            this.handle = handle;
        }

        @Override
        public void run() {
            MemorySegment h = handle;
            handle = null;
            if (h != null) {
                try {
                    RigAbi.cr_rig_destroy(h);
                } catch (Throwable ignored) {
                    // best effort at shutdown
                }
            }
        }
    }

    private Rig(List<RigJoint> joints, Supplier<List<RigJoint>> read, MemorySegment handle) {
        this.joints = joints;
        this.read = read;
        this.jointCount = RigAbi.cr_rig_joint_count(handle);
        this.state = new State(handle);
        this.cleanable = read == null ? CLEANER.register(this, state) : () -> { };
        this.headJoint = RigAbi.cr_rig_find_head(handle);
    }

    /**
     * Builds a rig over {@code joints} (1..65535).
     *
     * @throws IllegalStateException when the native rig is unavailable
     * @throws IllegalArgumentException when the joints are rejected
     */
    public static Rig create(List<RigJoint> joints) {
        CendaRig.requireAvailable();
        if (joints == null || joints.isEmpty()) {
            throw new IllegalArgumentException("A rig needs at least one joint");
        }
        try (Arena arena = Arena.ofConfined()) {
            int n = joints.size();
            MemorySegment descs = arena.allocate(CendaRig.JOINT_BYTES * n, 8);
            List<String> ids = new ArrayList<>(n);
            List<String> names = new ArrayList<>(n);
            for (int i = 0; i < n; i++) {
                RigJoint j = joints.get(i);
                long o = CendaRig.JOINT_BYTES * i;
                cr_joint_desc.set_parent(descs, o, j.parent());
                cr_joint_desc.set_kind(descs, o, j.kind() == RigJoint.Kind.BONE ? 1 : 0);
                cr_joint_desc.set_flags(descs, o, (j.hasGeometry() ? 1 : 0) | (j.hidden() ? 2 : 0));  // CR_JOINT_*
                cr_joint_desc.set_reserved(descs, o, 0);
                putVec(descs, o + 16, j.origin());
                putVec(descs, o + 28, j.pos());
                putVec(descs, o + 40, j.rotDeg());
                putVec(descs, o + 52, j.scale());
                putVec(descs, o + 64, j.endpoint());
                cr_joint_desc.set_reserved2(descs, o, 0f);
                ids.add(j.id());
                names.add(j.name());
            }
            MemorySegment handle = RigAbi.cr_rig_create(descs, n,
                CendaRig.strings(arena, ids), CendaRig.strings(arena, names));
            if (handle.equals(MemorySegment.NULL)) {
                throw new IllegalArgumentException("cr_rig_create: " + CendaRig.lastError());
            }
            return new Rig(List.copyOf(joints), null, handle);
        } catch (RuntimeException e) {
            throw e;
        } catch (Throwable t) {
            throw CendaRig.rethrow(t);
        }
    }

    /**
     * The rig inside a larger native object, which it goes with: {@link #close} does nothing to it.
     *
     * @param handle the {@code cr_rig}, as a segment that keeps that object alive
     * @param joints reads its joints, once, when somebody asks for them
     */
    public static Rig within(MemorySegment handle, Supplier<List<RigJoint>> joints) {
        return new Rig(null, joints, handle);
    }

    private static void putVec(MemorySegment s, long offset, Vector3fc v) {
        s.set(CendaRig.F32, offset, v.x());
        s.set(CendaRig.F32, offset + 4, v.y());
        s.set(CendaRig.F32, offset + 8, v.z());
    }

    MemorySegment handle() {
        MemorySegment h = state.handle;
        if (h == null) throw new IllegalStateException("Rig is closed");
        return h;
    }

    /**
     * The native {@code cr_rig*}, for other Cenda bindings that take a rig argument (for example
     * {@code com.openmason.engine.character}). Valid while this rig is open; the caller must keep the rig
     * reachable for the duration of its native call and must never free the handle.
     */
    public MemorySegment nativeHandle() {
        return handle();
    }

    /** The joints, in index order. */
    public List<RigJoint> joints() {
        List<RigJoint> known = joints;
        if (known == null) joints = known = List.copyOf(read.get());
        return known;
    }

    public int jointCount() {
        return jointCount;
    }

    /** Joint index by id, else exact name, else case-insensitive name; -1 when none. */
    public int find(String idOrName) {
        if (idOrName == null || idOrName.isEmpty()) return -1;
        try (Arena arena = Arena.ofConfined()) {
            return RigAbi.cr_rig_find(handle(), arena.allocateFrom(idOrName));
        }
    }

    /** Number of morph channels (shape-key weights every pose carries, OpenMason #171); 0 without. */
    public int morphCount() {
        return RigAbi.cr_rig_morph_count(handle());
    }

    /** A morph channel's name, null for a bad channel. */
    public String morphName(int channel) {
        MemorySegment name = RigAbi.cr_rig_morph_name(handle(), channel);
        return name.equals(MemorySegment.NULL) ? null : name.reinterpret(Integer.MAX_VALUE).getString(0);
    }

    /** The head-tracking joint (see {@code cr_rig_find_head}); -1 when none. */
    public int headJoint() {
        return headJoint;
    }

    /**
     * Rest-pose matrices (no base): {@code world[j]} = the joint's head frame, {@code childFrame[j]} = the
     * frame its children inherit (a bone's tail). Either array may be null; each needs
     * {@link #jointCount()} entries.
     */
    public void restWorld(Matrix4f[] world, Matrix4f[] childFrame) {
        int n = jointCount();
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment w = world != null ? arena.allocate(64L * n, 4) : MemorySegment.NULL;
            MemorySegment c = childFrame != null ? arena.allocate(64L * n, 4) : MemorySegment.NULL;
            int rc = RigAbi.cr_rig_rest_world(handle(), w, c);
            if (rc != CendaRig.OK) throw new IllegalStateException("cr_rig_rest_world: " + CendaRig.lastError());
            for (int i = 0; i < n; i++) {
                if (world != null) world[i] = JointPalette.read(w, i, world[i] != null ? world[i] : new Matrix4f());
                if (childFrame != null) {
                    childFrame[i] = JointPalette.read(c, i, childFrame[i] != null ? childFrame[i] : new Matrix4f());
                }
            }
        } catch (RuntimeException e) {
            throw e;
        } catch (Throwable t) {
            throw CendaRig.rethrow(t);
        }
    }

    /** Frees the native rig. Safe to call twice; the rig is unusable afterwards. */
    @Override
    public void close() {
        cleanable.clean();
    }
}
