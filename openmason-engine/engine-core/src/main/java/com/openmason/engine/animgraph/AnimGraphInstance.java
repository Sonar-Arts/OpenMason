package com.openmason.engine.animgraph;

import com.openmason.engine.abi.AnimGraphAbi;
import com.openmason.engine.abi.AnimGraphAbi.cg_montage_status;
import com.openmason.engine.abi.AnimGraphAbi.cg_node_debug;
import com.openmason.engine.abi.AnimGraphAbi.cg_notify;
import com.openmason.engine.abi.AnimGraphEditAbi;
import com.openmason.engine.abi.RigAbi;
import com.openmason.engine.abi.RigAbi.cr_joint_extra;
import com.openmason.engine.abi.RigAbi.cr_root_motion;
import com.openmason.engine.anim.AnimClipDocument;
import com.openmason.engine.character.CharacterDefinition;
import com.openmason.engine.rig.JointPalette;
import com.openmason.engine.rig.Rig;
import org.joml.Matrix4f;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.ref.Cleaner;
import java.util.ArrayList;
import java.util.List;

/**
 * One character's animation graph state ({@code cg_instance}; OpenMason #157): parameter values, the clips bound
 * to the graph's slots, montages, per-node state and pose buffers, all native. {@link #evaluate} is the one call per
 * frame (update, pose, compose); afterwards {@link #notifyCount()}, curves, {@link #rootMotion} and
 * {@link #debug} read the frame's outputs. Same parameters and time steps give bit-identical poses.
 *
 * <p>Keep the graph, the rig and the character open while the instance is in use. One thread at a time. Setting
 * parameters by index and evaluating allocate nothing; look indices up once ({@link AnimGraph#param}).
 */
public final class AnimGraphInstance implements AutoCloseable {

    private static final Cleaner CLEANER = Cleaner.create();

    /** {@link #setRootMotion}: the root moves in the pose (default). */
    public static final int ROOT_MOTION_KEEP = 0;
    /** {@link #setRootMotion}: the root is pinned in the pose; {@link #rootMotion} reports the motion. */
    public static final int ROOT_MOTION_EXTRACT = 1;

    /** {@link #modifierValue} keys (= rig.h {@code CR_VALUE_*} / anim_graph.h {@code CG_VALUE_*}, OpenMason #159). */
    public static final int VALUE_OUT_ANGLE = 64;      // orientationWarp: the eased angle
    public static final int VALUE_OUT_PELVIS = 65;     // strideWarp / footPlacement: the pelvis offset along up
    public static final int VALUE_PLAY_RATE = 128;     // strideWarp: the play rate it gave its clips
    public static final int VALUE_STRIDE = 129;        // strideWarp: the stride scale

    /** Per-leg value fields ({@code CR_LEG_*}, rig ABI 3): key = {@link #valueLeg(int, int)}. */
    public static final int LEG_LOCK = 0;              // footPlacement: the lock input fed this frame
    public static final int LEG_OUT_LOCKED = 1;        // footPlacement: 1 while locked
    public static final int LEG_OUT_GROUND = 2;        // footPlacement: its eased ground offset
    public static final int LEG_OUT_ALPHA = 3;         // footPlacement: how far it is pulled to its lock

    /**
     * The {@link #modifierValue} key of field {@code field} ({@code LEG_*}) of leg {@code leg} (0-based, in the
     * modifier's leg order): rig.h {@code CR_VALUE_LEG(leg, field) = 256 + 16 * leg + field}. Any number of legs
     * (ABI 2's keys 8 / 66 / 71 / 76 + leg stopped at 5 and are retired).
     */
    public static int valueLeg(int leg, int field) {
        return 256 + 16 * leg + field;
    }

    /** One upcall stub for every instance: the ground query of the evaluate in progress is a per-thread frame. */
    private static final MemorySegment GROUND_STUB = RigAbi.cr_ground_fn.pointer(AnimGraphInstance::groundUpcall, Arena.global());
    private static final ThreadLocal<GroundFrame> GROUND = new ThreadLocal<>();

    private static final class GroundFrame {
        GroundQuery query;
        final GroundProbes probes = new GroundProbes();
        Throwable failure;
    }

    /** {@link #composeView} views (= {@code CG_VIEW_*}, OpenMason #161). */
    public static final int VIEW_BODY = 0;
    public static final int VIEW_FIRST_PERSON = 1;

    /** {@link #setTarget} kinds (= {@code CR_TARGET_*}). */
    public static final int TARGET_NONE = 0;
    public static final int TARGET_MODEL = 1;
    public static final int TARGET_WORLD = 2;

    /** A notify edge the last frame crossed: {@code source} = clip slot (-1 for a montage, then {@code montage}). */
    public record Notify(String name, String payloadJson, int source, int montage, int index, int phase, float time,
                         float weight) {}

    /** A montage slot's state; {@code montage} -1 = idle. */
    public record MontageStatus(int montage, int section, float time, float weight, boolean blendingOut) {}

    /** Per-node debug snapshot. */
    public record NodeDebug(float influence, float time, float progress, int state, boolean active, boolean bound) {}

    private final AnimGraph graph;
    private final Rig rig;
    private final CharacterDefinition character;
    private final State state;
    private final Cleaner.Cleanable cleanable;
    private final int unresolvedMaskEntries;
    private final MemorySegment scratch;
    private final MemorySegment base;
    private final MemorySegment targetPos;
    private final MemorySegment targetRot;
    private final GroundFrame groundFrame = new GroundFrame();
    private final List<Object> retained = new ArrayList<>();  // retargeters bound to slots
    private MemorySegment extras = MemorySegment.NULL;
    private int extraCapacity;
    private int extraCount;

    private static final class State implements Runnable {
        volatile MemorySegment handle;

        State(MemorySegment handle) {
            this.handle = handle;
        }

        @Override
        public void run() {
            MemorySegment h = handle;
            handle = null;
            if (h != null && !h.equals(MemorySegment.NULL)) {
                try {
                    AnimGraphAbi.cg_instance_destroy(h);
                } catch (Throwable ignored) {
                    // best effort
                }
            }
        }
    }

    private AnimGraphInstance(AnimGraph graph, Rig rig, CharacterDefinition character, MemorySegment handle, int unresolved) {
        this.graph = graph;
        this.rig = rig;
        this.character = character;
        this.state = new State(handle);
        this.cleanable = CLEANER.register(this, state);
        this.unresolvedMaskEntries = unresolved;
        this.scratch = Arena.ofAuto().allocate(64, 8);
        this.base = Arena.ofAuto().allocate(64, 16);
        this.targetPos = Arena.ofAuto().allocate(12, 4);
        this.targetRot = Arena.ofAuto().allocate(16, 4);
    }

    /**
     * An instance of {@code graph} posing {@code rig}; {@code character} (may be null) binds role masks and role
     * tracks.
     */
    public static AnimGraphInstance create(AnimGraph graph, Rig rig, CharacterDefinition character) {
        CendaAnimGraph.requireAvailable();
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment unresolved = arena.allocate(CendaAnimGraph.I32);
            MemorySegment c = character == null ? MemorySegment.NULL : character.nativeHandle();
            MemorySegment h = AnimGraphAbi.cg_instance_create(graph.handle(), rig.nativeHandle(), c,
                unresolved);
            if (h.equals(MemorySegment.NULL)) throw new IllegalArgumentException("cg_instance_create: " + CendaAnimGraph.lastError());
            return new AnimGraphInstance(graph, rig, character, h, unresolved.get(CendaAnimGraph.I32, 0));
        } catch (RuntimeException e) {
            throw e;
        } catch (Throwable t) {
            throw CendaAnimGraph.rethrow(t);
        }
    }

    public AnimGraph graph() {
        return graph;
    }

    public Rig rig() {
        return rig;
    }

    public CharacterDefinition character() {
        return character;
    }

    /** Mask entries whose role or joint this rig / character lacks (they weigh nothing). */
    public int unresolvedMaskEntries() {
        return unresolvedMaskEntries;
    }

    private MemorySegment handle() {
        MemorySegment h = state.handle;
        if (h == null) throw new IllegalStateException("animation graph instance closed");
        return h;
    }

    /** Back to the start: parameter defaults, entry states, no montages. Bindings stay. */
    public void reset() {
        try {
            CendaAnimGraph.check(AnimGraphAbi.cg_instance_reset(handle()), "reset");
        } catch (RuntimeException e) {
            throw e;
        } catch (Throwable t) {
            throw CendaAnimGraph.rethrow(t);
        }
    }

    /**
     * Binds a clip to a slot (copied; role tracks bound to the character); null unbinds. Returns the number of role
     * tracks the character does not map.
     */
    public int bindSlot(int slot, AnimClipDocument clip) {
        try {
            MemorySegment c = clip == null ? MemorySegment.NULL : clip.nativeHandle();
            CendaAnimGraph.check(AnimGraphAbi.cg_instance_bind_slot(handle(), slot, c, scratch), "bindSlot");
            java.lang.ref.Reference.reachabilityFence(clip);
            return scratch.get(CendaAnimGraph.I32, 0);
        } catch (RuntimeException e) {
            throw e;
        } catch (Throwable t) {
            throw CendaAnimGraph.rethrow(t);
        }
    }

    public int bindSlot(String slot, AnimClipDocument clip) {
        int index = graph.slot(slot);
        if (index < 0) throw new IllegalArgumentException("no slot " + slot);
        return bindSlot(index, clip);
    }

    /**
     * Binds a clip made for {@code retargeter}'s SOURCE character to a slot (OpenMason #160): its clip node samples
     * it on the source rig and retargets each frame (this instance's rig must be the retargeter's target). The
     * instance keeps the retargeter reachable while bound. Returns the role tracks the source character lacks.
     */
    public int bindSlotRetargeted(int slot, AnimClipDocument clip, com.openmason.engine.character.Retargeter retargeter) {
        try {
            CendaAnimGraph.check(AnimGraphAbi.cg_instance_bind_slot_retarget(handle(), slot, clip.nativeHandle(),
                retargeter.nativeHandle(), scratch), "bindSlotRetargeted");
            java.lang.ref.Reference.reachabilityFence(clip);
            if (!retained.contains(retargeter)) retained.add(retargeter);
            return scratch.get(CendaAnimGraph.I32, 0);
        } catch (RuntimeException e) {
            throw e;
        } catch (Throwable t) {
            throw CendaAnimGraph.rethrow(t);
        }
    }

    public int bindSlotRetargeted(String slot, AnimClipDocument clip, com.openmason.engine.character.Retargeter retargeter) {
        int index = graph.slot(slot);
        if (index < 0) throw new IllegalArgumentException("no slot " + slot);
        return bindSlotRetargeted(index, clip, retargeter);
    }

    /** Registers a montage clip (its sections are point notifies named {@code section:<name>}); returns its id. */
    public int addMontage(AnimClipDocument clip) {
        try {
            int id = AnimGraphAbi.cg_instance_add_montage(handle(), clip.nativeHandle());
            CendaAnimGraph.check(id, "addMontage");
            java.lang.ref.Reference.reachabilityFence(clip);
            return id;
        } catch (RuntimeException e) {
            throw e;
        } catch (Throwable t) {
            throw CendaAnimGraph.rethrow(t);
        }
    }

    public void setFloat(int param, float value) {
        try {
            CendaAnimGraph.check(AnimGraphAbi.cg_instance_set_float(handle(), param, value), "setFloat");
        } catch (RuntimeException e) {
            throw e;
        } catch (Throwable t) {
            throw CendaAnimGraph.rethrow(t);
        }
    }

    public void setInt(int param, int value) {
        try {
            CendaAnimGraph.check(AnimGraphAbi.cg_instance_set_int(handle(), param, value), "setInt");
        } catch (RuntimeException e) {
            throw e;
        } catch (Throwable t) {
            throw CendaAnimGraph.rethrow(t);
        }
    }

    public void setBool(int param, boolean value) {
        try {
            CendaAnimGraph.check(AnimGraphAbi.cg_instance_set_bool(handle(), param, value ? 1 : 0), "setBool");
        } catch (RuntimeException e) {
            throw e;
        } catch (Throwable t) {
            throw CendaAnimGraph.rethrow(t);
        }
    }

    /** Sets a trigger; it stays set until a transition consumes it. */
    public void fireTrigger(int param) {
        try {
            CendaAnimGraph.check(AnimGraphAbi.cg_instance_fire_trigger(handle(), param), "fireTrigger");
        } catch (RuntimeException e) {
            throw e;
        } catch (Throwable t) {
            throw CendaAnimGraph.rethrow(t);
        }
    }

    public void resetTrigger(int param) {
        try {
            CendaAnimGraph.check(AnimGraphAbi.cg_instance_reset_trigger(handle(), param), "resetTrigger");
        } catch (RuntimeException e) {
            throw e;
        } catch (Throwable t) {
            throw CendaAnimGraph.rethrow(t);
        }
    }

    public void setVec2(int param, float x, float y) {
        try {
            CendaAnimGraph.check(AnimGraphAbi.cg_instance_set_vec2(handle(), param, x, y), "setVec2");
        } catch (RuntimeException e) {
            throw e;
        } catch (Throwable t) {
            throw CendaAnimGraph.rethrow(t);
        }
    }

    /** A parameter's value (x; a vec2's y in {@code out[1]}). */
    public float[] param(int param, float[] out) {
        try {
            CendaAnimGraph.check(AnimGraphAbi.cg_instance_get_param(handle(), param, scratch), "param");
        } catch (RuntimeException e) {
            throw e;
        } catch (Throwable t) {
            throw CendaAnimGraph.rethrow(t);
        }
        out[0] = scratch.get(CendaAnimGraph.F32, 0);
        out[1] = scratch.get(CendaAnimGraph.F32, 4);
        return out;
    }

    /**
     * Sets a pose-modifier target ({@link AnimGraph#targets}): {@link #TARGET_MODEL} or {@link #TARGET_WORLD}
     * (world goes through the base matrix of {@link #evaluate}) position and rotation quaternion (x, y, z, w; all
     * zero = identity), or {@link #TARGET_NONE} (the modifiers reading it rest). Allocation-free.
     */
    public void setTarget(int target, int kind, float x, float y, float z, float qx, float qy, float qz, float qw) {
        targetPos.set(CendaAnimGraph.F32, 0, x);
        targetPos.set(CendaAnimGraph.F32, 4, y);
        targetPos.set(CendaAnimGraph.F32, 8, z);
        targetRot.set(CendaAnimGraph.F32, 0, qx);
        targetRot.set(CendaAnimGraph.F32, 4, qy);
        targetRot.set(CendaAnimGraph.F32, 8, qz);
        targetRot.set(CendaAnimGraph.F32, 12, qw);
        try {
            CendaAnimGraph.check(AnimGraphAbi.cg_instance_set_target(handle(), target, kind, targetPos, targetRot),
                "setTarget");
        } catch (RuntimeException e) {
            throw e;
        } catch (Throwable t) {
            throw CendaAnimGraph.rethrow(t);
        }
    }

    /** A target position with no rotation. */
    public void setTarget(int target, int kind, float x, float y, float z) {
        setTarget(target, kind, x, y, z, 0f, 0f, 0f, 1f);
    }

    public void clearTarget(int target) {
        setTarget(target, TARGET_NONE, 0f, 0f, 0f, 0f, 0f, 0f, 1f);
    }

    public void setRootMotion(int mode) {
        try {
            CendaAnimGraph.check(AnimGraphAbi.cg_instance_set_root_motion(handle(), mode), "setRootMotion");
        } catch (RuntimeException e) {
            throw e;
        } catch (Throwable t) {
            throw CendaAnimGraph.rethrow(t);
        }
    }

    /**
     * Walks the shortest transition chain to {@code state}, one transition a frame; throws when none leads there. A machine that is
     * not active yet goes when it becomes so, from its entry state.
     */
    public void travel(int machineNode, int stateIndex) {
        try {
            CendaAnimGraph.check(AnimGraphAbi.cg_instance_travel(handle(), machineNode, stateIndex), "travel");
        } catch (RuntimeException e) {
            throw e;
        } catch (Throwable t) {
            throw CendaAnimGraph.rethrow(t);
        }
    }

    /** The machine's current state index (the target of a running transition). */
    public int state(int machineNode) {
        try {
            CendaAnimGraph.check(AnimGraphAbi.cg_instance_state(handle(), machineNode, scratch,
                scratch.asSlice(4), scratch.asSlice(8)), "state");
        } catch (RuntimeException e) {
            throw e;
        } catch (Throwable t) {
            throw CendaAnimGraph.rethrow(t);
        }
        return scratch.get(CendaAnimGraph.I32, 0);
    }

    /** The running transition's progress (1 = settled). */
    public float stateBlend(int machineNode) {
        state(machineNode);
        return scratch.get(CendaAnimGraph.F32, 8);
    }

    /** Plays a montage into a montage slot (see anim_graph.h); {@code section} null = the start. */
    public void playMontage(int slot, int montage, float rate, float blendIn, float blendOut, String section) {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment s = section == null ? MemorySegment.NULL : arena.allocateFrom(section);
            CendaAnimGraph.check(AnimGraphAbi.cg_instance_montage_play(handle(), slot, montage, rate, blendIn,
                blendOut, s), "playMontage");
        } catch (RuntimeException e) {
            throw e;
        } catch (Throwable t) {
            throw CendaAnimGraph.rethrow(t);
        }
    }

    public void stopMontage(int slot, float blendOut) {
        try {
            CendaAnimGraph.check(AnimGraphAbi.cg_instance_montage_stop(handle(), slot, blendOut), "stopMontage");
        } catch (RuntimeException e) {
            throw e;
        } catch (Throwable t) {
            throw CendaAnimGraph.rethrow(t);
        }
    }

    public void jumpMontage(int slot, String section) {
        try (Arena arena = Arena.ofConfined()) {
            CendaAnimGraph.check(AnimGraphAbi.cg_instance_montage_jump(handle(), slot, arena.allocateFrom(section)),
                "jumpMontage");
        } catch (RuntimeException e) {
            throw e;
        } catch (Throwable t) {
            throw CendaAnimGraph.rethrow(t);
        }
    }

    /** After {@code section} play {@code next} (null = play on; equal = loop). */
    public void setMontageNext(int slot, String section, String next) {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment n = next == null ? MemorySegment.NULL : arena.allocateFrom(next);
            CendaAnimGraph.check(AnimGraphAbi.cg_instance_montage_set_next(handle(), slot,
                arena.allocateFrom(section), n), "setMontageNext");
        } catch (RuntimeException e) {
            throw e;
        } catch (Throwable t) {
            throw CendaAnimGraph.rethrow(t);
        }
    }

    public MontageStatus montageStatus(int slot) {
        try {
            CendaAnimGraph.check(AnimGraphAbi.cg_instance_montage_status(handle(), slot, scratch), "montageStatus");
        } catch (RuntimeException e) {
            throw e;
        } catch (Throwable t) {
            throw CendaAnimGraph.rethrow(t);
        }
        return new MontageStatus(cg_montage_status.get_montage(scratch), cg_montage_status.get_section(scratch),
            cg_montage_status.get_time(scratch), cg_montage_status.get_weight(scratch), cg_montage_status.get_blending_out(scratch) != 0);
    }

    /** Forget the extras added since the last frame. */
    public AnimGraphInstance clearExtras() {
        extraCount = 0;
        return this;
    }

    /** A per-joint extra for the next {@link #evaluate} (head tracking / code-driven turns, as {@code RigPoser}). */
    public AnimGraphInstance extra(int joint, float preYawDeg, float prePitchDeg, float addX, float addY, float addZ) {
        if (joint < 0) return this;
        if (extraCount == extraCapacity) {
            int cap = Math.max(4, extraCapacity * 2);
            MemorySegment grown = Arena.ofAuto().allocate(CendaAnimGraph.EXTRA_BYTES * cap, 8);
            if (extraCount > 0) grown.copyFrom(extras.asSlice(0, CendaAnimGraph.EXTRA_BYTES * extraCount));
            extras = grown;
            extraCapacity = cap;
        }
        long o = CendaAnimGraph.EXTRA_BYTES * extraCount++;
        cr_joint_extra.set_joint(extras, o, joint);
        cr_joint_extra.set_pre_yaw_deg(extras, o, preYawDeg);
        cr_joint_extra.set_pre_pitch_deg(extras, o, prePitchDeg);
        cr_joint_extra.set_add_rot_deg(extras, o, 0, addX);
        cr_joint_extra.set_add_rot_deg(extras, o, 1, addY);
        cr_joint_extra.set_add_rot_deg(extras, o, 2, addZ);
        return this;
    }

    /**
     * The one call per frame: advances by {@code dt} seconds, poses, and composes with the current extras under
     * {@code baseMatrix} (null = identity) into {@code out}. Allocation-free once {@code out} has grown.
     */
    public JointPalette evaluate(float dt, Matrix4f baseMatrix, JointPalette out) {
        int n = rig.jointCount();
        out.ensureCapacity(n);
        MemorySegment baseSeg = MemorySegment.NULL;
        if (baseMatrix != null) {
            writeMatrix(base, baseMatrix);
            baseSeg = base;
        }
        MemorySegment extraSeg = extraCount == 0 ? MemorySegment.NULL : extras;
        MemorySegment h = handle();
        boolean ground = groundFrame.query != null;
        GroundFrame outer = null;
        if (ground) {
            outer = GROUND.get();
            groundFrame.failure = null;
            GROUND.set(groundFrame);
        }
        int rc;
        try {
            rc = AnimGraphAbi.cg_instance_evaluate(h, dt, extraSeg, extraCount, baseSeg, out.nativeSkin(),
                out.nativeWorld(), MemorySegment.NULL);
        } catch (RuntimeException e) {
            throw e;
        } catch (Throwable t) {
            throw CendaAnimGraph.rethrow(t);
        } finally {
            if (ground) GROUND.set(outer);  // set, not remove: keeps the thread's entry (no allocation next frame)
        }
        if (ground && groundFrame.failure != null) {
            Throwable t = groundFrame.failure;
            groundFrame.failure = null;
            throw CendaAnimGraph.rethrow(t);
        }
        CendaAnimGraph.check(rc, "evaluate");
        out.nativeWritten(n);
        return out;
    }

    /**
     * Composes a view of the last {@link #evaluate} (no time passes; OpenMason #161) with the current extras under
     * {@code baseMatrix} (null = identity) into {@code out}: {@link #VIEW_BODY} = what {@link #evaluate} wrote,
     * {@link #VIEW_FIRST_PERSON} = it plus the root's {@code "view": "firstPerson"} layers (for the first-person
     * palette pass {@code FirstPersonProjection}'s pull x the character's base). Allocation-free once {@code out}
     * has grown.
     */
    public JointPalette composeView(int view, Matrix4f baseMatrix, JointPalette out) {
        int n = rig.jointCount();
        out.ensureCapacity(n);
        MemorySegment baseSeg = MemorySegment.NULL;
        if (baseMatrix != null) {
            writeMatrix(base, baseMatrix);
            baseSeg = base;
        }
        MemorySegment extraSeg = extraCount == 0 ? MemorySegment.NULL : extras;
        int rc;
        rc = AnimGraphAbi.cg_instance_compose_view(handle(), view, extraSeg, extraCount, baseSeg,
            out.nativeSkin(), out.nativeWorld(), MemorySegment.NULL);
        CendaAnimGraph.check(rc, "composeView");
        out.nativeWritten(n);
        return out;
    }

    /**
     * The ground query of the graph's {@code footPlacement} modifiers (OpenMason #159), or null for the flat plane
     * at their {@code groundHeight}. Called inside {@link #evaluate} on the evaluating thread, once per
     * footPlacement modifier, with every probe of every leg.
     */
    public void setGround(GroundQuery query) {
        if (query != null && GROUND_STUB == null) throw new IllegalStateException("ground upcall stub unavailable");
        MemorySegment fn = query == null ? MemorySegment.NULL : GROUND_STUB;
        try {
            CendaAnimGraph.check(AnimGraphAbi.cg_instance_set_ground(handle(), fn, MemorySegment.NULL), "setGround");
        } catch (RuntimeException e) {
            throw e;
        } catch (Throwable t) {
            throw CendaAnimGraph.rethrow(t);
        }
        groundFrame.query = query;
    }

    /**
     * A modifier's value after the last {@link #evaluate} ({@code VALUE_*} keys, rig.h {@code CR_VALUE_*}): foot
     * locks, the pelvis offset, the eased warp angle, a stride warp's play rate and stride scale. 0 for a key the
     * modifier lacks or a modifier left out. Allocation-free.
     */
    public float modifierValue(int modifier, int key) {
        return AnimGraphAbi.cg_instance_modifier_value(handle(), modifier, key);
    }

    // Native code calls this inside an evaluate. Must never throw: an exception escaping an upcall terminates the
    // JVM. A host failure is kept and rethrown from evaluate.
    @SuppressWarnings("unused")
    private static int groundUpcall(long user, long probes, int count, long hits) {
        GroundFrame frame = GROUND.get();
        if (frame == null || frame.query == null) return -1;
        try {
            frame.probes.bind(probes, hits, count);
            frame.query.query(frame.probes);
            return 0;
        } catch (Throwable t) {
            if (frame.failure == null) frame.failure = t;
            return -1;
        } finally {
            frame.probes.bind(0L, 0L, 0);
        }
    }

    private static void writeMatrix(MemorySegment s, Matrix4f m) {
        s.set(CendaAnimGraph.F32, 0, m.m00()); s.set(CendaAnimGraph.F32, 4, m.m01());
        s.set(CendaAnimGraph.F32, 8, m.m02()); s.set(CendaAnimGraph.F32, 12, m.m03());
        s.set(CendaAnimGraph.F32, 16, m.m10()); s.set(CendaAnimGraph.F32, 20, m.m11());
        s.set(CendaAnimGraph.F32, 24, m.m12()); s.set(CendaAnimGraph.F32, 28, m.m13());
        s.set(CendaAnimGraph.F32, 32, m.m20()); s.set(CendaAnimGraph.F32, 36, m.m21());
        s.set(CendaAnimGraph.F32, 40, m.m22()); s.set(CendaAnimGraph.F32, 44, m.m23());
        s.set(CendaAnimGraph.F32, 48, m.m30()); s.set(CendaAnimGraph.F32, 52, m.m31());
        s.set(CendaAnimGraph.F32, 56, m.m32()); s.set(CendaAnimGraph.F32, 60, m.m33());
    }

    /** The last frame's local pose: 9 floats per joint (pos, rot degrees, scale). */
    public float[] localPose(float[] out) {
        int n = rig.jointCount();
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment seg = arena.allocate(36L * n, 4);
            CendaAnimGraph.check(AnimGraphAbi.cg_instance_local_pose(handle(), seg), "localPose");
            MemorySegment.copy(seg, CendaAnimGraph.F32, 0, out, 0, n * 9);
            return out;
        } catch (RuntimeException e) {
            throw e;
        } catch (Throwable t) {
            throw CendaAnimGraph.rethrow(t);
        }
    }

    public int notifyCount() {
        return AnimGraphAbi.cg_instance_notify_count(handle());
    }

    public Notify notifyAt(int index) {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment rec = arena.allocate(CendaAnimGraph.NOTIFY_BYTES, 4);
            MemorySegment name = arena.allocate(CendaAnimGraph.ADDR);
            MemorySegment payload = arena.allocate(CendaAnimGraph.ADDR);
            CendaAnimGraph.check(AnimGraphAbi.cg_instance_notify_get(handle(), index, rec, name, payload), "notify");
            String p = CendaAnimGraph.string(payload.get(CendaAnimGraph.ADDR, 0));
            return new Notify(CendaAnimGraph.string(name.get(CendaAnimGraph.ADDR, 0)), p == null || p.isEmpty() ? null : p,
                cg_notify.get_source(rec), cg_notify.get_montage(rec), cg_notify.get_notify(rec),
                cg_notify.get_phase(rec), cg_notify.get_time(rec), cg_notify.get_weight(rec));
        } catch (RuntimeException e) {
            throw e;
        } catch (Throwable t) {
            throw CendaAnimGraph.rethrow(t);
        }
    }

    /** Every notify the last frame crossed. */
    public List<Notify> notifies() {
        int n = notifyCount();
        List<Notify> out = new ArrayList<>(n);
        for (int i = 0; i < n; i++) out.add(notifyAt(i));
        return out;
    }

    /** Curve names of the bound clips, in first-bound order (indices for {@link #curve}). */
    public List<String> curveNames() {
        int n = AnimGraphAbi.cg_instance_curve_count(handle());
        List<String> out = new ArrayList<>(n);
        for (int i = 0; i < n; i++) out.add(CendaAnimGraph.string(AnimGraphAbi.cg_instance_curve_name(handle(), i)));
        return out;
    }

    /** The last frame's value of curve {@code index}. */
    public float curve(int index) {
        return AnimGraphAbi.cg_instance_curve_value(handle(), index);
    }

    /** The last frame's root motion: {@code out[0..2]} translation (root start frame), {@code out[3]} yaw degrees. */
    public float[] rootMotion(float[] out) {
        try {
            CendaAnimGraph.check(AnimGraphAbi.cg_instance_root_motion(handle(), scratch), "rootMotion");
        } catch (RuntimeException e) {
            throw e;
        } catch (Throwable t) {
            throw CendaAnimGraph.rethrow(t);
        }
        for (int i = 0; i < 3; i++) out[i] = cr_root_motion.get_translation(scratch, i);
        out[3] = cr_root_motion.get_yaw_deg(scratch);
        return out;
    }

    /**
     * The weight of each input of a node in the last evaluate (#164 debugger): blend-space samples, state-machine
     * states (conduits left out), or for a layer node the base's share then each layer's weight.
     *
     * @throws IllegalArgumentException for a node without weighted inputs (a clip)
     */
    public float[] debugWeights(int node) {
        try (Arena arena = Arena.ofConfined()) {
            int n = AnimGraphEditAbi.cg_instance_debug_weights(handle(), node, MemorySegment.NULL, 0);
            if (n < 0) throw new IllegalArgumentException("debugWeights: " + CendaAnimGraph.lastError());
            MemorySegment out = arena.allocate(CendaAnimGraph.F32, Math.max(1, n));
            int got = AnimGraphEditAbi.cg_instance_debug_weights(handle(), node, out, n);
            return out.asSlice(0, 4L * Math.min(n, got)).toArray(CendaAnimGraph.F32);
        } catch (RuntimeException e) {
            throw e;
        } catch (Throwable t) {
            throw CendaAnimGraph.rethrow(t);
        }
    }

    /** Per-instance buffer of {@link #morphWeights} (the rig's morph channels), allocated on first use. */
    private MemorySegment morphBuffer;

    /**
     * The last evaluate's MORPH WEIGHTS (OpenMason #171) of a view ({@link #VIEW_BODY} / {@link #VIEW_FIRST_PERSON}):
     * one per rig morph channel (= the mesh's targets), clip morph tracks blended through the graph and its
     * {@code morphs} drives applied. Writes min(channels, out.length) floats; returns the channel count (0 for a rig
     * without channels: nothing written). Allocation-free after the first call. A
     * {@code ModelAppearance} takes the result; a draw clamps it to each target's range.
     */
    public int morphWeights(int view, float[] out) {
        int n = rig.morphCount();
        if (n == 0 || out == null) return n;
        if (morphBuffer == null) morphBuffer = Arena.ofAuto().allocate(4L * n, 4);
        try {
            int got = AnimGraphAbi.cg_instance_morph_weights(handle(), view, morphBuffer, n);
            if (got < 0) throw new IllegalArgumentException("morphWeights: " + CendaAnimGraph.lastError());
        } catch (RuntimeException e) {
            throw e;
        } catch (Throwable t) {
            throw CendaAnimGraph.rethrow(t);
        }
        MemorySegment.copy(morphBuffer, CendaAnimGraph.F32, 0, out, 0, Math.min(n, out.length));
        return n;
    }

    /** Per-instance buffer of {@link #nodeDebug} (one record per node), allocated on first use. */
    private MemorySegment nodeDebugBuffer;

    /**
     * Allocation-free read of one node's last-evaluate values (what {@link #debug} lists): {@code out[0]} influence,
     * {@code out[1]} clip time, {@code out[2]} normalized progress. Returns whether the node was active. For hosts that
     * follow a node every frame (a gait phase) without building the whole list.
     */
    public boolean nodeDebug(int node, float[] out) {
        int n = graph.nodes().size();
        if (node < 0 || node >= n) throw new IndexOutOfBoundsException("node " + node);
        if (nodeDebugBuffer == null) {
            nodeDebugBuffer = Arena.ofAuto().allocate(CendaAnimGraph.DEBUG_BYTES * Math.max(1, n), 4);
        }
        try {
            CendaAnimGraph.check(AnimGraphAbi.cg_instance_debug(handle(), nodeDebugBuffer), "debug");
        } catch (RuntimeException e) {
            throw e;
        } catch (Throwable t) {
            throw CendaAnimGraph.rethrow(t);
        }
        long o = CendaAnimGraph.DEBUG_BYTES * node;
        out[0] = cg_node_debug.get_influence(nodeDebugBuffer, o);
        out[1] = cg_node_debug.get_time(nodeDebugBuffer, o);
        out[2] = cg_node_debug.get_progress(nodeDebugBuffer, o);
        return (cg_node_debug.get_flags(nodeDebugBuffer, o) & 1) != 0;
    }

    /** One record per graph node. */
    public List<NodeDebug> debug() {
        int n = graph.nodes().size();
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment seg = arena.allocate(CendaAnimGraph.DEBUG_BYTES * Math.max(1, n), 4);
            CendaAnimGraph.check(AnimGraphAbi.cg_instance_debug(handle(), seg), "debug");
            List<NodeDebug> out = new ArrayList<>(n);
            for (int i = 0; i < n; i++) {
                long o = CendaAnimGraph.DEBUG_BYTES * i;
                int flags = cg_node_debug.get_flags(seg, o);
                out.add(new NodeDebug(cg_node_debug.get_influence(seg, o), cg_node_debug.get_time(seg, o),
                    cg_node_debug.get_progress(seg, o), cg_node_debug.get_state(seg, o), (flags & 1) != 0, (flags & 2) != 0));
            }
            return out;
        } catch (RuntimeException e) {
            throw e;
        } catch (Throwable t) {
            throw CendaAnimGraph.rethrow(t);
        }
    }

    @Override
    public void close() {
        cleanable.clean();
    }
}
