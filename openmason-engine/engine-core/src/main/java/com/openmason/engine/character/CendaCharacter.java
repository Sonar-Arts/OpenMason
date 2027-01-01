package com.openmason.engine.character;

import com.openmason.engine.abi.CharacterAbi;
import com.openmason.engine.abi.CharacterAbi.cc_metrics;

import java.lang.foreign.AddressLayout;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;

/**
 * FFM symbols of the Cenda character definition ({@code cc_*} in {@code libcenda_kernels}, contract in
 * {@code cenda/native/kernels/include/cenda/character.h}; the {@code .omchar} format is native too, in
 * {@code libomformat}). Only the library handshake and the method handles live here;
 * {@link CharacterDefinition} is the API.
 *
 * <p>No Java fallback: when the library is missing or fails the {@code cc_abi_version} handshake,
 * {@link #isAvailable()} is false, {@link #unavailableReason()} says why, and using a definition throws.
 */
public final class CendaCharacter {

    static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT;
    static final ValueLayout.OfLong I64 = ValueLayout.JAVA_LONG;
    static final ValueLayout.OfFloat F32 = ValueLayout.JAVA_FLOAT;
    static final AddressLayout ADDR = ValueLayout.ADDRESS;

    /** {@code cc_metrics}. */
    static final long METRICS_BYTES = cc_metrics.BYTES;

    static final int OK = CharacterAbi.CC_OK;
    static final int ERR_VERSION = CharacterAbi.CC_ERR_VERSION;
    static final int ERR_LOCKED = CharacterAbi.CC_ERR_LOCKED;
    static final int ERR_INVALID = CharacterAbi.CC_ERR_INVALID;
    static final int ERR_RANGE = CharacterAbi.CC_ERR_RANGE;

    static final int FIELD_NAME = CharacterAbi.CC_FIELD_NAME;
    static final int FIELD_OBJECT_ID = CharacterAbi.CC_FIELD_OBJECT_ID;
    static final int FIELD_PROFILE = CharacterAbi.CC_FIELD_PROFILE;
    static final int FIELD_ANIM_GRAPH = CharacterAbi.CC_FIELD_ANIM_GRAPH;
    static final int FIELD_MODEL_REF = CharacterAbi.CC_FIELD_MODEL_REF;
    static final int FIELD_APPEARANCE = CharacterAbi.CC_FIELD_APPEARANCE;
    static final int FIELD_JOINT_HASH = CharacterAbi.CC_FIELD_JOINT_HASH;
    static final int FIELD_FACING = CharacterAbi.CC_FIELD_FACING;

    static final int PROFILE_ID = CharacterAbi.CC_PROFILE_ID;
    static final int PROFILE_NAME = CharacterAbi.CC_PROFILE_NAME;
    static final int PROFILE_DESCRIPTION = CharacterAbi.CC_PROFILE_DESCRIPTION;

    private static final String FAILURE = CharacterAbi.API.failure();
    // Retargeting (#160, cenda/retarget.h; still CC ABI 1).
    // Character editing (#163, cenda/character_edit.h; still CC ABI 1).

    private CendaCharacter() {
    }

    /** True when the native character module loaded and passed its handshake. */
    public static boolean isAvailable() {
        return FAILURE == null;
    }

    /** Why the native character module is unavailable, or null when it is available. */
    public static String unavailableReason() {
        return FAILURE;
    }

    static void requireAvailable() {
        if (FAILURE != null) {
            throw new IllegalStateException("Cenda character module unavailable: " + FAILURE);
        }
    }

    static String lastError() {
        try {
            return string(CharacterAbi.cc_last_error());
        } catch (Throwable t) {
            return "unknown error";
        }
    }

    /** A native NUL-terminated string (owned by the library) as a Java string; NULL gives null. */
    static String string(MemorySegment cString) {
        if (cString == null || cString.equals(MemorySegment.NULL)) return null;
        return cString.reinterpret(Long.MAX_VALUE).getString(0);
    }

    static RuntimeException rethrow(Throwable t) {
        if (t instanceof RuntimeException r) return r;
        if (t instanceof Error e) throw e;
        return new IllegalStateException(t);
    }
}
