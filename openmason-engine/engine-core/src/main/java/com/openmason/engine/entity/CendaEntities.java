package com.openmason.engine.entity;

import com.openmason.engine.abi.EntityAbi;
import com.openmason.engine.abi.EntityAbi.ce_body;
import com.openmason.engine.abi.EntityAbi.ce_clip_state;
import com.openmason.engine.abi.EntityAbi.ce_filter;
import com.openmason.engine.abi.EntityAbi.ce_ray_hit;
import com.openmason.engine.abi.EntityAbi.ce_type_desc;

import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;

/**
 * FFM symbols of the Cenda entity model ({@code ce_*} in {@code libcenda_kernels}, contract in
 * {@code cenda/native/kernels/include/cenda/entity.h}, OpenMason #114). Only the library handshake
 * and the method handles live here; {@link EntityWorld} is the API.
 *
 * <p>The entity model has no Java fallback: when the library is missing or fails the
 * {@code ce_abi_version} handshake, {@link #isAvailable()} is false, {@link #unavailableReason()}
 * says why, and {@link EntityWorld#create} throws with that reason.
 */
public final class CendaEntities {

    static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT;
    static final ValueLayout.OfLong I64 = ValueLayout.JAVA_LONG;
    static final ValueLayout.OfFloat F32 = ValueLayout.JAVA_FLOAT;
    static final ValueLayout.OfDouble F64 = ValueLayout.JAVA_DOUBLE;
    static final ValueLayout ADDR = ValueLayout.ADDRESS;

    // struct sizes (entity.h)
    static final long TYPE_DESC_BYTES = ce_type_desc.BYTES; // ABI 3: no model yaw offset
    static final long BODY_BYTES = ce_body.BYTES; // ABI 4: the hit box
    static final long FILTER_BYTES = ce_filter.BYTES;
    static final long CLIP_BYTES = ce_clip_state.BYTES;
    static final long RAY_HIT_BYTES = ce_ray_hit.BYTES;

    private static final String FAILURE = EntityAbi.API.failure();

    private CendaEntities() {
    }

    /** True when the native entity model loaded and passed its handshake. */
    public static boolean isAvailable() {
        return FAILURE == null;
    }

    /** Why the entity model is unavailable, or null when it is available. */
    public static String unavailableReason() {
        return FAILURE;
    }

    static String lastError() {
        try {
            MemorySegment text = EntityAbi.ce_last_error();
            return text.reinterpret(1024).getString(0);
        } catch (Throwable t) {
            return "unknown error";
        }
    }

    static RuntimeException rethrow(Throwable t) {
        if (t instanceof RuntimeException r) return r;
        if (t instanceof Error e) throw e;
        return new IllegalStateException(t);
    }
}
