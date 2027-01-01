package com.openmason.engine.rig;

import com.openmason.engine.abi.RigAbi;
import com.openmason.engine.abi.RigAbi.cr_joint_extra;
import com.openmason.engine.abi.RigAbi.cr_layer;
import org.joml.Matrix4f;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.ref.Reference;
import java.util.List;

/**
 * Poses a {@link Rig} into a {@link JointPalette} through the native {@code cr_rig_pose}: base clip +
 * weighted overlays + per-joint extras (head tracking, code-driven turns). Holds reusable native
 * scratch, so a poser belongs to one thread (keep one per renderer / use {@link #local()}).
 */
public final class RigPoser {

    /** One overlay layer: clip, elapsed seconds since it started (unwrapped), caller weight 0..1. */
    public record Overlay(RigClip clip, float time, float weight) {}

    private static final ThreadLocal<RigPoser> LOCAL = ThreadLocal.withInitial(RigPoser::new);

    /** The calling thread's poser. */
    public static RigPoser local() {
        return LOCAL.get();
    }

    private MemorySegment layers = MemorySegment.NULL;
    private int layerCapacity;
    private MemorySegment extras = MemorySegment.NULL;
    private int extraCapacity;
    private int extraCount;
    private MemorySegment base = MemorySegment.NULL;
    private MemorySegment locals = MemorySegment.NULL;
    private int localsCapacity;

    public RigPoser() {
        base = Arena.ofAuto().allocate(64, 16);
    }

    /** Forget the extras added since the last pose. */
    public RigPoser clearExtras() {
        extraCount = 0;
        return this;
    }

    /**
     * Adds a per-joint extra for the next pose: pre-rotation yaw/pitch in degrees (applied about the
     * joint's pivot before its own rotation — head tracking) and additive Euler degrees.
     * Joints < 0 are ignored. Extras stay until {@link #clearExtras()}.
     */
    public RigPoser extra(int joint, float preYawDeg, float prePitchDeg, float addX, float addY, float addZ) {
        if (joint < 0) return this;
        if (extraCount == extraCapacity) {
            int cap = Math.max(4, extraCapacity * 2);
            MemorySegment grown = Arena.ofAuto().allocate(CendaRig.EXTRA_BYTES * cap, 8);
            if (extraCount > 0) grown.copyFrom(extras.asSlice(0, CendaRig.EXTRA_BYTES * extraCount));
            extras = grown;
            extraCapacity = cap;
        }
        long o = CendaRig.EXTRA_BYTES * extraCount++;
        cr_joint_extra.set_joint(extras, o, joint);
        cr_joint_extra.set_pre_yaw_deg(extras, o, preYawDeg);
        cr_joint_extra.set_pre_pitch_deg(extras, o, prePitchDeg);
        cr_joint_extra.set_add_rot_deg(extras, o, 0, addX);
        cr_joint_extra.set_add_rot_deg(extras, o, 1, addY);
        cr_joint_extra.set_add_rot_deg(extras, o, 2, addZ);
        return this;
    }

    /**
     * Poses {@code rig}: {@code baseClip} at {@code baseTime} elapsed seconds (null = rest pose),
     * {@code overlays} folded on top, the extras added since {@link #clearExtras()} applied, all under
     * {@code baseMatrix} (null = identity). Writes the skin and world matrices of every joint into
     * {@code out} (grown as needed).
     */
    public JointPalette pose(Rig rig, RigClip baseClip, float baseTime, List<Overlay> overlays,
                             Matrix4f baseMatrix, JointPalette out) {
        int n = rig.jointCount();
        out.ensureCapacity(n);
        int layerCount = layers(overlays);
        MemorySegment baseSeg = MemorySegment.NULL;
        if (baseMatrix != null) {
            JointPalette.write(base, 0, baseMatrix);
            baseSeg = base;
        }
        MemorySegment clipSeg = baseClip == null ? MemorySegment.NULL : baseClip.handle();
        MemorySegment layerSeg = layerCount == 0 ? MemorySegment.NULL : layers;
        MemorySegment extraSeg = extraCount == 0 ? MemorySegment.NULL : extras;
        try {
            int rc = RigAbi.cr_rig_pose(rig.handle(), clipSeg, baseTime,
                layerSeg, layerCount, extraSeg, extraCount,
                baseSeg, out.skinSegment(), out.worldSegment(), MemorySegment.NULL);
            if (rc != CendaRig.OK) throw new IllegalArgumentException("cr_rig_pose: " + CendaRig.lastError());
        } catch (RuntimeException e) {
            throw e;
        } catch (Throwable t) {
            throw CendaRig.rethrow(t);
        }
        Reference.reachabilityFence(overlays); // the layers hold bare addresses of its clips
        out.setCount(n);
        return out;
    }

    /** Writes {@code overlays} into {@link #layers}; returns how many. The caller keeps them reachable for its native call. */
    private int layers(List<Overlay> overlays) {
        int count = overlays == null ? 0 : overlays.size();
        if (count > layerCapacity) {
            layerCapacity = Math.max(4, count);
            layers = Arena.ofAuto().allocate(CendaRig.LAYER_BYTES * layerCapacity, 8);
        }
        for (int i = 0; i < count; i++) {
            Overlay ov = overlays.get(i);
            long o = CendaRig.LAYER_BYTES * i;
            cr_layer.set_clip(layers, o, ov == null || ov.clip() == null ? MemorySegment.NULL : ov.clip().handle());
            cr_layer.set_time(layers, o, ov == null ? 0f : ov.time());
            cr_layer.set_weight(layers, o, ov == null ? 0f : ov.weight());
        }
        return count;
    }

    /**
     * The one pose call per character per frame (CR ABI 2): runs {@code program} on {@code workspace}, then
     * composes {@code slot} with the extras added since {@link #clearExtras()} under {@code baseMatrix} (null =
     * identity) into {@code out}. Allocation-free once the program, the extras and {@code out} have grown.
     */
    public JointPalette evaluate(PoseWorkspace workspace, PoseProgram program, int slot, Matrix4f baseMatrix,
                                 JointPalette out) {
        int n = workspace.rig().jointCount();
        out.ensureCapacity(n);
        MemorySegment baseSeg = MemorySegment.NULL;
        if (baseMatrix != null) {
            JointPalette.write(base, 0, baseMatrix);
            baseSeg = base;
        }
        MemorySegment extraSeg = extraCount == 0 ? MemorySegment.NULL : extras;
        try {
            int rc = RigAbi.cr_poses_evaluate(workspace.handle(), program.ops(), program.size(), slot,
                extraSeg, extraCount, baseSeg, out.skinSegment(), out.worldSegment(), MemorySegment.NULL);
            if (rc != CendaRig.OK) throw new IllegalArgumentException("cr_poses_evaluate: " + CendaRig.lastError());
        } catch (RuntimeException e) {
            throw e;
        } catch (Throwable t) {
            throw CendaRig.rethrow(t);
        }
        Reference.reachabilityFence(program);
        out.setCount(n);
        return out;
    }

    /**
     * The shape-key weights of the frame {@link #pose} composes from the same inputs: the rig's defaults, then what the clips key.
     * Writes min(channels, out.length) weights and returns the channel count; 0 when the rig has none.
     */
    public int morphWeights(Rig rig, RigClip baseClip, float baseTime, List<Overlay> overlays, float[] out) {
        int layerCount = layers(overlays);
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment weights = arena.allocate(CendaRig.F32, Math.max(1, out.length));
            int n = RigAbi.cr_rig_morph_weights(rig.handle(), baseClip == null ? MemorySegment.NULL : baseClip.handle(), baseTime,
                    layerCount == 0 ? MemorySegment.NULL : layers, layerCount, weights, out.length);
            if (n < 0) throw new IllegalArgumentException("cr_rig_morph_weights: " + CendaRig.lastError());
            MemorySegment.copy(weights, CendaRig.F32, 0, out, 0, Math.min(n, out.length));
            return n;
        } finally {
            Reference.reachabilityFence(overlays);
        }
    }

    /**
     * Poses {@code rig} from explicit local transforms ({@code locals}: 9 floats per joint — pos, rot
     * degrees, scale — or null for the rest pose) plus the current extras, under {@code baseMatrix}.
     */
    public JointPalette poseLocals(Rig rig, float[] localValues, Matrix4f baseMatrix, JointPalette out) {
        int n = rig.jointCount();
        out.ensureCapacity(n);
        MemorySegment localSeg = MemorySegment.NULL;
        if (localValues != null) {
            if (localValues.length < n * 9) {
                throw new IllegalArgumentException("Need 9 local floats per joint: " + localValues.length + " < " + n * 9);
            }
            if (localsCapacity < n) {
                localsCapacity = Math.max(n, localsCapacity * 2);
                locals = Arena.ofAuto().allocate(36L * localsCapacity, 4);
            }
            MemorySegment.copy(localValues, 0, locals, CendaRig.F32, 0, n * 9);
            localSeg = locals;
        }
        MemorySegment baseSeg = MemorySegment.NULL;
        if (baseMatrix != null) {
            JointPalette.write(base, 0, baseMatrix);
            baseSeg = base;
        }
        MemorySegment extraSeg = extraCount == 0 ? MemorySegment.NULL : extras;
        try {
            int rc = RigAbi.cr_rig_pose_locals(rig.handle(), localSeg,
                extraSeg, extraCount,
                baseSeg, out.skinSegment(), out.worldSegment(), MemorySegment.NULL);
            if (rc != CendaRig.OK) throw new IllegalArgumentException("cr_rig_pose_locals: " + CendaRig.lastError());
        } catch (RuntimeException e) {
            throw e;
        } catch (Throwable t) {
            throw CendaRig.rethrow(t);
        }
        out.setCount(n);
        return out;
    }
}
