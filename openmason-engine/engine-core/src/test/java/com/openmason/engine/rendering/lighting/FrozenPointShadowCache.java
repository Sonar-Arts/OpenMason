// FROZEN PARITY COPY - NEVER EDIT. engine-core com.openmason.engine.rendering.shadow.PointShadowCache as it was at git HEAD before OpenMason #131 moved it into the
// native library (mason/lights.h, mlt_*). Only the package and the class name changed; the body is
// verbatim, so the parity tests compare the native port against exactly what the engine ran before.
package com.openmason.engine.rendering.lighting;

import org.joml.Vector3f;
import org.joml.Vector3fc;
import java.util.Arrays;

/** Keeps each depth cube paired with its exact light position until its position or terrain changes. */
public final class FrozenPointShadowCache {
    private final Vector3f[] positions;
    private final boolean[] valid;

    public FrozenPointShadowCache(int capacity) {
        if (capacity <= 0) throw new IllegalArgumentException("Invalid cache size");
        positions = new Vector3f[capacity];
        valid = new boolean[capacity];
        for (int i = 0; i < capacity; i++) positions[i] = new Vector3f();
    }

    public boolean needsRefresh(int slot, Vector3fc position) {
        return !valid[slot] || !positions[slot].equals(position);
    }

    public void rendered(int slot, Vector3fc position) {
        positions[slot].set(position);
        valid[slot] = true;
    }

    public void retain(int count) { Arrays.fill(valid, count, valid.length, false); }

    public void invalidate() { Arrays.fill(valid, false); }
}
