package com.openmason.engine.rig;

import com.openmason.engine.abi.RigAbi;
import com.openmason.engine.abi.RigAbi.cr_first_person_desc;
import com.openmason.engine.abi.RigAbi.cr_joint_desc;
import com.openmason.engine.abi.RigAbi.cr_joint_extra;
import com.openmason.engine.abi.RigAbi.cr_layer;
import com.openmason.engine.abi.RigAbi.cr_stabilizer_desc;

import java.lang.foreign.AddressLayout;
import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;

/**
 * FFM symbols of the Cenda rig ({@code cr_*} in {@code libcenda_kernels}, contract in
 * {@code cenda/native/kernels/include/cenda/rig.h}): skeletons, clips and posing. {@link Rig}, {@link RigClip} and
 * {@link RigPoser} are the API.
 *
 * <p>No Java fallback: when the library is missing or fails the {@code cr_abi_version} handshake,
 * {@link #isAvailable()} is false, {@link #unavailableReason()} says why, and creating a rig throws.
 */
public final class CendaRig {

    static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT;
    static final ValueLayout.OfFloat F32 = ValueLayout.JAVA_FLOAT;
    static final AddressLayout ADDR = ValueLayout.ADDRESS;

    /** {@code cr_joint_desc}. */
    static final long JOINT_BYTES = cr_joint_desc.BYTES;
    /** {@code cr_layer}: pointer + two floats. */
    static final long LAYER_BYTES = cr_layer.BYTES;
    /** {@code cr_joint_extra}. */
    static final long EXTRA_BYTES = cr_joint_extra.BYTES;

    static final int OK = RigAbi.CR_OK;

    private static final String FAILURE = RigAbi.API.failure();
    /** {@code cr_first_person_desc} / {@code cr_stabilizer_desc} sizes. */
    static final long FIRST_PERSON_DESC_BYTES = cr_first_person_desc.BYTES;
    static final long STABILIZER_DESC_BYTES = cr_stabilizer_desc.BYTES;

    private CendaRig() {
    }

    /** True when the native rig loaded and passed its handshake. */
    public static boolean isAvailable() {
        return FAILURE == null;
    }

    /** Why the native rig is unavailable, or null when it is available. */
    public static String unavailableReason() {
        return FAILURE;
    }

    static void requireAvailable() {
        if (FAILURE != null) {
            throw new IllegalStateException("Cenda rig unavailable: " + FAILURE);
        }
    }

    static String lastError() {
        try {
            MemorySegment text = RigAbi.cr_last_error();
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

    /** Marshals a list of strings as a {@code const char* const*} array (null entries stay null). */
    static MemorySegment strings(Arena arena, java.util.List<String> values) {
        if (values == null || values.isEmpty()) return MemorySegment.NULL;
        MemorySegment array = arena.allocate(ADDR, values.size());
        for (int i = 0; i < values.size(); i++) {
            String v = values.get(i);
            array.setAtIndex(ADDR, i, v == null ? MemorySegment.NULL : arena.allocateFrom(v));
        }
        return array;
    }
}
