package com.openmason.engine.animgraph;

import com.openmason.engine.abi.AnimGraphAbi;
import com.openmason.engine.abi.AnimGraphAbi.cg_montage_status;
import com.openmason.engine.abi.AnimGraphAbi.cg_node_debug;
import com.openmason.engine.abi.AnimGraphAbi.cg_notify;
import com.openmason.engine.abi.RigAbi.cr_joint_extra;

import java.lang.foreign.AddressLayout;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;

/**
 * FFM symbols of the Cenda animation graph ({@code cg_*} in {@code libcenda_kernels}, contract in
 * {@code cenda/native/kernels/include/cenda/anim_graph.h}; OpenMason #157). Only the handshake and the method
 * handles live here; {@link AnimGraph} and {@link AnimGraphInstance} are the API.
 *
 * <p>No Java fallback: when the library is missing or fails the {@code cg_abi_version} handshake,
 * {@link #isAvailable()} is false and using a graph throws.
 */
public final class CendaAnimGraph {

    static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT;
    static final ValueLayout.OfLong I64 = ValueLayout.JAVA_LONG;
    static final ValueLayout.OfFloat F32 = ValueLayout.JAVA_FLOAT;
    static final AddressLayout ADDR = ValueLayout.ADDRESS;

    static final int OK = 0;
    static final int ERR_FORMAT = AnimGraphAbi.CG_ERR_FORMAT;
    static final int ERR_VERSION = AnimGraphAbi.CG_ERR_VERSION;
    static final int ERR_STATE = AnimGraphAbi.CG_ERR_STATE;
    static final int ERR_HOST = AnimGraphAbi.CG_ERR_HOST;

    /** {@code cr_ground_fn} (rig.h, #159) with its pointers as raw addresses: an upcall allocates no segment. */

    /** {@code cg_notify}. */
    static final long NOTIFY_BYTES = cg_notify.BYTES;
    /** {@code cg_montage_status}. */
    static final long MONTAGE_STATUS_BYTES = cg_montage_status.BYTES;
    /** {@code cg_node_debug}. */
    static final long DEBUG_BYTES = cg_node_debug.BYTES;
    /** {@code cr_joint_extra}. */
    static final long EXTRA_BYTES = cr_joint_extra.BYTES;

    private static final String FAILURE = AnimGraphAbi.API.failure();
    // Graph editing (#164, cenda/anim_graph_edit.h; still CG ABI 1).

    private CendaAnimGraph() {
    }

    /** True when the native graph loaded and passed its handshake. */
    public static boolean isAvailable() {
        return FAILURE == null;
    }

    /** Why the native graph is unavailable, or null. */
    public static String unavailableReason() {
        return FAILURE;
    }

    static void requireAvailable() {
        if (FAILURE != null) throw new IllegalStateException("Cenda animation graph unavailable: " + FAILURE);
    }

    static String lastError() {
        try {
            return (AnimGraphAbi.cg_last_error()).reinterpret(4096).getString(0);
        } catch (Throwable t) {
            return "unknown error";
        }
    }

    static String string(MemorySegment s) {
        return s == null || s.equals(MemorySegment.NULL) ? null : s.reinterpret(1 << 20).getString(0);
    }

    static RuntimeException rethrow(Throwable t) {
        if (t instanceof RuntimeException r) return r;
        if (t instanceof Error e) throw e;
        return new IllegalStateException(t);
    }

    static void check(int rc, String what) {
        if (rc == ERR_STATE) throw new IllegalStateException(what + ": " + lastError());
        if (rc < 0) throw new IllegalArgumentException(what + ": " + lastError());
    }
}
