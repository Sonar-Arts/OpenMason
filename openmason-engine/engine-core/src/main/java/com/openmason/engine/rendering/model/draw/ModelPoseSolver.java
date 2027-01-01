package com.openmason.engine.rendering.model.draw;

import com.openmason.engine.entity.model.EntityGeometry;
import com.openmason.engine.rendering.RenderOrigin;
import com.openmason.engine.rig.JointPalette;
import com.openmason.engine.rig.Rig;
import com.openmason.engine.rig.RigJoint;
import com.openmason.engine.rig.RigPoser;
import com.openmason.engine.rig.SocketSet;
import org.joml.Matrix4f;
import org.joml.Vector3f;

import java.util.ArrayList;
import java.util.List;

/**
 * Pose adapter for part/bone models over the native rig ({@code cenda/rig.h}, {@link RigPoser}): the
 * per-joint SKIN matrices {@code K(j) = base·W_pose(j)·W_rest(j)⁻¹} of a {@link ClipLayers} frame, and
 * the world frame of named attachment points (sockets). The pose math (clip sampling, layering, the
 * part/bone hierarchy, head tracking) is native; this class only marshals.
 *
 * <p>Joint {@code i} of a model is its part {@code i}; bones follow the parts. A rigid part's vertices
 * draw with its own skin matrix, skinned vertices blend the matrices of their joints ({@link #pose} →
 * {@link JointPalette}).
 *
 * <pre>
 *   base        = T(position) · Ry(yaw) · S(scale)
 *   K(joint)    = base · W_pose(joint) · W_rest(joint)⁻¹
 *   socketWorld = K(host joint) · T(localPos) · R_xyz(localRotDeg) · S(localScale)
 * </pre>
 * Head tracking inserts {@code Ry(yaw) · Rx(pitch)} before the head joint's local pose rotation, so its
 * descendants inherit the turn about the animated neck ({@link Rig#headJoint()}).
 */
public final class ModelPoseSolver {

    /**
     * Code-driven rotation for named joints (parts or bones), layered on top of whatever the clip (or
     * rest pose) gives them — how gameplay drives a joint no clip can know about. Rotates about the
     * joint's own pivot, so children follow.
     */
    @FunctionalInterface
    public interface PartOverrides {
        /** Euler degrees added to {@code partName}'s rotation, or null to leave it alone. */
        Vector3f extraRotationDeg(String partName);
    }

    private static final ThreadLocal<JointPalette> SCRATCH = ThreadLocal.withInitial(JointPalette::new);

    private ModelPoseSolver() {
        throw new UnsupportedOperationException("Utility class");
    }

    /**
     * The base model transform {@code T(position) · Ry(yawDegrees) · S(scale)},
     * built in <b>render space</b> ({@link RenderOrigin}). Model meshes carry no
     * normals — the lit pass differentiates the interpolated position — and a
     * derivative amplifies coordinate error, so absolute world coordinates degrade
     * into per-pixel lighting noise far from the origin. Every matrix downstream is
     * therefore render-space; {@link RenderOrigin#toWorld} recovers world positions.
     */
    public static Matrix4f baseMatrix(Vector3f position, float yawDegrees, Vector3f scale) {
        return RenderOrigin.modelAt(position.x, position.y, position.z)
                .rotateY((float) Math.toRadians(yawDegrees))
                .scale(scale);
    }

    /**
     * Poses every joint of {@code geometry}'s rig into {@code out} (skin + world matrices).
     *
     * @param overrides code-driven joint rotations, or null
     */
    public static JointPalette pose(EntityGeometry geometry, ClipLayers layers, Matrix4f base,
                                    float headYawDeg, float headPitchDeg, PartOverrides overrides,
                                    JointPalette out) {
        Rig rig = geometry.rig();
        RigPoser poser = RigPoser.local().clearExtras();
        int head = (headYawDeg != 0f || headPitchDeg != 0f) ? rig.headJoint() : -1;
        boolean headDone = false;
        if (overrides != null) {
            List<RigJoint> joints = rig.joints();
            for (int j = 0; j < joints.size(); j++) {
                Vector3f extra = overrides.extraRotationDeg(joints.get(j).name());
                boolean isHead = j == head;
                if (extra == null && !isHead) continue;
                poser.extra(j, isHead ? headYawDeg : 0f, isHead ? headPitchDeg : 0f,
                        extra != null ? extra.x : 0f, extra != null ? extra.y : 0f, extra != null ? extra.z : 0f);
                headDone |= isHead;
            }
        }
        if (head >= 0 && !headDone) {
            poser.extra(head, headYawDeg, headPitchDeg, 0f, 0f, 0f);
        }
        ClipLayers l = layers != null ? layers : ClipLayers.REST;
        poser.pose(rig, l.baseClip(), l.baseTime(), overlays(l), base, out);
        poser.clearExtras();
        return out;
    }

    private static List<RigPoser.Overlay> overlays(ClipLayers layers) {
        if (layers.overlays().isEmpty()) return List.of();
        List<RigPoser.Overlay> out = new ArrayList<>(layers.overlays().size());
        for (ClipLayers.Overlay o : layers.overlays()) out.add(new RigPoser.Overlay(o.clip(), o.time(), o.weight()));
        return out;
    }

    /**
     * The shape-key weights of the frame {@link #pose} draws from the same {@code layers}, one per key: their defaults with what the
     * clips key folded in like the joints. Returns {@code out} (a new array when it is null or too short), or null when the model has
     * no shape keys.
     */
    public static float[] morphWeights(EntityGeometry geometry, ClipLayers layers, float[] out) {
        int n = geometry.rig().morphCount();
        if (n == 0) return null;
        float[] result = out != null && out.length >= n ? out : new float[n];
        ClipLayers l = layers != null ? layers : ClipLayers.REST;
        RigPoser.local().morphWeights(geometry.rig(), l.baseClip(), l.baseTime(), overlays(l), result);
        return result;
    }

    /**
     * World matrix of the named socket (case-insensitive) at the given pose, written
     * into {@code dest} and returned — or {@code null} when the socket is unknown, or
     * names a host joint that no longer exists (id and name fallback both miss), so
     * callers skip rendering rather than mount at the model origin.
     */
    public static Matrix4f socketWorldMatrix(EntityGeometry geometry, ClipLayers layers, Matrix4f base,
                                             float headYawDeg, float headPitchDeg,
                                             String socketName, Matrix4f dest) {
        if (geometry == null || socketName == null) return null;
        SocketSet sockets = geometry.sockets();
        int index = sockets.find(socketName);
        if (index < 0) return null;
        JointPalette palette = sockets.info(index).joint() == SocketSet.ROOT ? null
                : pose(geometry, layers, base, headYawDeg, headPitchDeg, null, SCRATCH.get());
        return sockets.frame(index, palette, null, base, dest);
    }

    /**
     * Socket frame from an already-posed palette (no second pose): {@code K(host)·T·R·S}, the base for
     * a model-root socket. Null when the socket or its host is unknown. Resolved natively over the model's
     * {@link EntityGeometry#sockets}.
     */
    public static Matrix4f socketWorldMatrix(EntityGeometry geometry, JointPalette palette, Matrix4f base,
                                             String socketName, Matrix4f dest) {
        if (geometry == null || socketName == null) return null;
        SocketSet sockets = geometry.sockets();
        int index = sockets.find(socketName);
        if (index < 0) return null;
        return sockets.frame(index, palette, null, base, dest);
    }
}
