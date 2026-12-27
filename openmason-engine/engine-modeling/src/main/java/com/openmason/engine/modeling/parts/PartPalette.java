package com.openmason.engine.modeling.parts;

import com.openmason.engine.modeling.core.NativeModel;
import com.openmason.engine.rig.JointPalette;
import com.openmason.engine.rig.PackedSkin;
import com.openmason.engine.rig.Skin;
import org.joml.Matrix4f;

import java.lang.foreign.MemorySegment;
import java.util.Arrays;
import java.util.List;

/**
 * Draws parts where they are over a mesh baked where they were: every render corner is skinned to a slot of a palette, so a
 * gizmo drag or a preview pose costs one palette a frame. Binding and matrices are native ({@code med_palette_bind},
 * {@code med_palette_fill}); this remembers when to bind again and asks the {@link PartSkinSource} for skins and pose.
 *
 * <p>Slot 0 is the model matrix (what belongs to no part), then one slot a part, then one for each joint a part's skin uses.
 */
public final class PartPalette {

    /** The joint in a packed skin that means the part itself. */
    private static final int RIGID_MARK = 65535;

    private final NativeModel model;
    private NativeModel.Binding binding;
    private boolean structureDirty = true;
    private boolean boundPosing;
    private long boundRevision;
    private long version;
    private boolean lastDeformed;
    private long lastFillBakes = -1;

    public PartPalette(NativeModel model) {
        this.model = model;
    }

    /** The mesh or the parts changed: bind again at the next {@link #refresh}. */
    public void invalidate() {
        structureDirty = true;
    }

    /** The skin of the render corners, or null before the first {@link #refresh}. */
    public PackedSkin packed() {
        return binding == null ? null : binding.skin();
    }

    /** Changes with {@link #packed()}. */
    public long version() {
        return version;
    }

    public int slotCount() {
        return binding == null ? 0 : binding.slots();
    }

    /** Whether the last {@link #fill} drew something where it is not baked, and no bake has happened since. */
    public boolean lastFillDeformed(ModelPartManager parts) {
        return lastDeformed && lastFillBakes == parts.getRebuildCount();
    }

    /** Binds the corners if the structure, the skins or whether they are posed changed. */
    public void refresh(ModelPartManager parts) {
        PartSkinSource source = parts.getPartSkinSource();
        boolean posing = source != null && source.posing();
        long revision = posing ? source.revision() : 0L;
        if (!structureDirty && binding != null && posing == boundPosing && revision == boundRevision) return;
        binding = model.bindPalette(posing ? skins(parts.getAllParts(), source) : null);
        structureDirty = false;
        boundPosing = posing;
        boundRevision = revision;
        version++;
    }

    private static PackedSkin[] skins(List<ModelPartDescriptor> parts, PartSkinSource source) {
        PackedSkin[] out = new PackedSkin[parts.size()];
        for (int i = 0; i < out.length; i++) {
            Skin skin = source.skinOf(parts.get(i).id());
            if (skin == null || skin.weightedCount() == 0) continue;
            int[] mark = new int[skin.vertexCount()];
            Arrays.fill(mark, RIGID_MARK);
            out[i] = skin.pack(mark);
        }
        return out;
    }

    /**
     * Fills the palette for one draw.
     *
     * @param base the model matrix
     * @return true when a slot is not {@code base}: something is drawn where it is not baked
     */
    public boolean fill(ModelPartManager parts, Matrix4f base, JointPalette out) {
        int slots = Math.max(1, slotCount());
        out.ensureCapacity(slots);
        Matrix4f[] joints = null;
        Matrix4f[] rest = null;
        PartSkinSource source = parts.getPartSkinSource();
        List<ModelPartDescriptor> all = parts.getAllParts();
        if (slots > 1 + all.size() && source != null && source.posing()) {
            PartSkinSource.Pose pose = source.pose(all);
            joints = pose.jointSkin();
            rest = all.stream().map(p -> pose.partRest().get(p.id())).toArray(Matrix4f[]::new);
        }
        lastDeformed = model.fillPalette(base, joints, rest, out.nativeSkin(), slots);
        MemorySegment.copy(out.nativeSkin(), 0, out.nativeWorld(), 0, 64L * slots);
        out.nativeWritten(slots);
        lastFillBakes = parts.getRebuildCount();
        return lastDeformed;
    }

    /** What the vertex shader makes of the baked corners with a palette (tests and diagnostics). */
    public float[] deform(float[] bakedCorners, JointPalette palette) {
        PackedSkin packed = packed();
        if (packed == null) return bakedCorners.clone();
        float[] out = new float[bakedCorners.length];
        Matrix4f m = new Matrix4f();
        int n = Math.min(packed.vertexCount(), bakedCorners.length / 3);
        for (int c = 0; c < n; c++) {
            double x = 0, y = 0, z = 0;
            float px = bakedCorners[c * 3], py = bakedCorners[c * 3 + 1], pz = bakedCorners[c * 3 + 2];
            int off = packed.ranges()[c * 2];
            int count = packed.ranges()[c * 2 + 1];
            for (int k = 0; k < count; k++) {
                int slot = Short.toUnsignedInt(packed.influences()[(off + k) * 2]);
                double w = Short.toUnsignedInt(packed.influences()[(off + k) * 2 + 1]) / 65535.0;
                palette.skinMatrix(slot, m);
                x += w * (m.m00() * px + m.m10() * py + m.m20() * pz + m.m30());
                y += w * (m.m01() * px + m.m11() * py + m.m21() * pz + m.m31());
                z += w * (m.m02() * px + m.m12() * py + m.m22() * pz + m.m32());
            }
            out[c * 3] = (float) x;
            out[c * 3 + 1] = (float) y;
            out[c * 3 + 2] = (float) z;
        }
        return out;
    }
}
