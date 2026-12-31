package com.openmason.engine.physics;

import com.openmason.engine.abi.PhysicsAbi;
import com.openmason.engine.abi.PhysicsAbi.cp_aabb;
import com.openmason.engine.abi.PhysicsAbi.cp_body;
import com.openmason.engine.abi.PhysicsAbi.cp_box;
import com.openmason.engine.abi.PhysicsAbi.cp_fluid;
import com.openmason.engine.abi.PhysicsAbi.cp_fluid_sample;
import com.openmason.engine.abi.PhysicsAbi.cp_hit;
import com.openmason.engine.abi.PhysicsAbi.cp_integrator;
import com.openmason.engine.abi.PhysicsAbi.cp_stats;
import com.openmason.engine.abi.PhysicsAbi.cp_world_desc;

import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;

/**
 * FFM symbols of Cenda physics ({@code cp_*} in {@code libcenda_kernels}, contract in
 * {@code cenda/native/kernels/include/cenda/physics.h}, OpenMason #117). Only the library handshake
 * and the method handles live here; {@link PhysicsWorld} is the API.
 *
 * <p>Physics has no Java fallback: when the library is missing or fails the {@code cp_abi_version}
 * handshake, {@link #isAvailable()} is false, {@link #unavailableReason()} says why, and
 * {@link PhysicsWorld#create} throws with that reason.
 */
public final class CendaPhysics {

    static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT;
    static final ValueLayout.OfLong I64 = ValueLayout.JAVA_LONG;
    static final ValueLayout.OfFloat F32 = ValueLayout.JAVA_FLOAT;
    static final ValueLayout.OfDouble F64 = ValueLayout.JAVA_DOUBLE;
    static final ValueLayout.OfShort I16 = ValueLayout.JAVA_SHORT;
    static final java.lang.foreign.AddressLayout ADDR = ValueLayout.ADDRESS;

    // struct sizes (physics.h, ABI 2)
    static final long BOX_BYTES = cp_box.BYTES;   // cp_box: cell-local floats (shapes)
    static final long AABB_BYTES = cp_aabb.BYTES;  // cp_aabb: frame doubles (dynamic boxes, overlaps, hitboxes)
    static final long FLUID_BYTES = cp_fluid.BYTES;
    static final long DESC_BYTES = cp_world_desc.BYTES;
    static final long STATS_BYTES = cp_stats.BYTES;
    static final long BODY_BYTES = cp_body.BYTES;
    static final long INTEGRATOR_BYTES = cp_integrator.BYTES;
    static final long SAMPLE_BYTES = cp_fluid_sample.BYTES;
    static final long HIT_BYTES = cp_hit.BYTES;

    private static final String FAILURE = PhysicsAbi.API.failure();

    private CendaPhysics() {
    }

    /** True when native physics loaded and passed its handshake. */
    public static boolean isAvailable() {
        return FAILURE == null;
    }

    /** Why native physics is unavailable, or null when it is available. */
    public static String unavailableReason() {
        return FAILURE;
    }

    static String lastError() {
        try {
            MemorySegment text = PhysicsAbi.cp_last_error();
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
