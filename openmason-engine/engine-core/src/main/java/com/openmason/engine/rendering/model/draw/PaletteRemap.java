package com.openmason.engine.rendering.model.draw;

import com.openmason.engine.abi.ModelDrawAbi;
import com.openmason.engine.rig.JointPalette;
import com.openmason.engine.rig.Rig;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.ref.Cleaner;
import java.util.Arrays;

import static com.openmason.engine.rendering.model.draw.ModelDraw.*;

/**
 * Carries the pose of one skeleton over to a model built on a copy of it ({@code mmd_remap}): clothing, that moves exactly
 * as the body under it. Every bone of the model is matched to the host's by id, then by name; the model's own mesh follows
 * the host's part of that name, else its root part. Made once a (model, host) pair; needs no GL.
 */
public final class PaletteRemap {

    private static final Cleaner CLEANER = Cleaner.create();

    private final MemorySegment ptr;
    private final int[] joints;

    /** @throws IllegalArgumentException naming the bone when the host lacks one of the model's */
    public static PaletteRemap between(Rig model, Rig host) {
        API.require();
        return new PaletteRemap(model, host);
    }

    private PaletteRemap(Rig model, Rig host) {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment made = made(ModelDrawAbi.mmd_remap_create(model.nativeHandle(), host.nativeHandle()));
            ptr = made;
            CLEANER.register(this, () -> destroy(made));
            int n = check(ModelDrawAbi.mmd_remap_joints(made, MemorySegment.NULL));
            MemorySegment out = arena.allocate(I32, Math.max(1, n));
            check(ModelDrawAbi.mmd_remap_joints(made, out));
            joints = Arrays.copyOf(out.toArray(I32), n);
        }
    }

    private static void destroy(MemorySegment ptr) {
        ModelDrawAbi.mmd_remap_destroy(ptr);
    }

    /** The host's joint of each of the model's. */
    public int[] joints() {
        return joints.clone();
    }

    /**
     * Fills {@code out} with the model's skin matrices in the pose {@code host}; false (nothing written) when that is the
     * pose of a smaller skeleton. World matrices are not carried over.
     */
    public boolean apply(JointPalette host, JointPalette out) {
        for (int j : joints) if (j >= host.count()) return false;
        out.ensureCapacity(joints.length);
        check(ModelDrawAbi.mmd_remap_apply(ptr, host.nativeSkin(), host.count(), out.nativeSkin()));
        out.nativeWritten(joints.length);
        return true;
    }
}
