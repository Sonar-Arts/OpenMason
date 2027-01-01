package com.openmason.engine.rig;

import com.openmason.engine.abi.RigAbi;
import com.openmason.engine.abi.RigAbi.cr_pose_op;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.util.Arrays;

/**
 * What {@link RigPoser#evaluate} does with the slots of a {@link PoseWorkspace}, in order ({@code cr_pose_op}, {@code cenda/rig.h}).
 * Refill the same one each frame: {@link #clear} keeps its memory. The clips and inertializers it names stay reachable until then.
 */
public final class PoseProgram {

    /** {@link #sample}: every joint is driven, one the clip does not key at its rest pose. */
    public static final int DRIVE_ALL = RigAbi.CR_POSE_DRIVE_ALL;

    private MemorySegment ops = MemorySegment.NULL;
    private int count;
    private Object[] keep = new Object[0];

    /** Forgets every op, and what they named. */
    public PoseProgram clear() {
        Arrays.fill(keep, 0, count, null);
        count = 0;
        return this;
    }

    int size() {
        return count;
    }

    MemorySegment ops() {
        return count == 0 ? MemorySegment.NULL : ops;
    }

    private long next(int op, int dst, Object ref) {
        if (count == keep.length) {
            keep = Arrays.copyOf(keep, Math.max(8, count * 2));
            MemorySegment grown = Arena.ofAuto().allocate(cr_pose_op.BYTES * keep.length, 8);
            MemorySegment.copy(ops, 0, grown, 0, cr_pose_op.BYTES * count);
            ops = grown;
        }
        long o = cr_pose_op.BYTES * count;
        for (long z = 0; z < cr_pose_op.BYTES; z += 4) ops.set(CendaRig.I32, o + z, 0);  // no slice object
        cr_pose_op.set_op(ops, o, op);
        cr_pose_op.set_dst(ops, o, dst);
        keep[count++] = ref;
        return o;
    }

    /** dst = the rest pose (nothing driven). */
    public PoseProgram rest(int dst) {
        next(RigAbi.CR_OP_REST, dst, null);
        return this;
    }

    /** dst = {@code clip} at {@code time} elapsed seconds (wrapped or clamped); {@code flags}: {@link #DRIVE_ALL} or 0. */
    public PoseProgram sample(int dst, RigClip clip, float time, int flags) {
        long o = next(RigAbi.CR_OP_SAMPLE, dst, clip);
        cr_pose_op.set_object(ops, o, clip.handle());
        cr_pose_op.set_time(ops, o, time);
        cr_pose_op.set_flags(ops, o, flags);
        return this;
    }

    /** dst += what is left of the inertializer's transition after {@code dt} more seconds; it records dst. */
    public PoseProgram inertialize(int dst, Inertializer inertializer, float dt) {
        long o = next(RigAbi.CR_OP_INERTIALIZE, dst, inertializer);
        cr_pose_op.set_object(ops, o, inertializer.handle());
        cr_pose_op.set_param(ops, o, dt);
        return this;
    }
}
