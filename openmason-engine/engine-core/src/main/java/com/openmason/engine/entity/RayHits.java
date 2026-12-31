package com.openmason.engine.entity;

import com.openmason.engine.abi.EntityAbi.ce_ray_hit;

import java.lang.foreign.MemorySegment;
import java.util.Arrays;

import static com.openmason.engine.entity.CendaEntities.F32;
import static com.openmason.engine.entity.CendaEntities.I64;
import static com.openmason.engine.entity.CendaEntities.RAY_HIT_BYTES;

/**
 * The entities a ray entered, nearest first, as {@link EntityWorld#queryRay} filled them in: a
 * reusable buffer of handles and entry distances ({@code ce_ray_hit}).
 */
public final class RayHits {

    private long[] handles = new long[16];
    private float[] distances = new float[16];
    private int size;

    public int size() {
        return size;
    }

    public boolean isEmpty() {
        return size == 0;
    }

    /** The {@code i}-th entity entered. */
    public long handle(int i) {
        return handles[java.util.Objects.checkIndex(i, size)];
    }

    /** Where the ray enters it, in units of the ray's direction; 0 when it starts inside. */
    public float t(int i) {
        return distances[java.util.Objects.checkIndex(i, size)];
    }

    void set(MemorySegment hits, int count) {
        if (count > handles.length) {
            int n = Math.max(count, handles.length * 2);
            handles = Arrays.copyOf(handles, n);
            distances = Arrays.copyOf(distances, n);
        }
        for (int i = 0; i < count; i++) {
            handles[i] = ce_ray_hit.get_handle(hits, i * ce_ray_hit.BYTES);
            distances[i] = ce_ray_hit.get_t(hits, i * ce_ray_hit.BYTES);
        }
        size = count;
    }
}
