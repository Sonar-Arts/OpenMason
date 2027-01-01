package com.openmason.engine.character;

import com.openmason.engine.abi.AppearanceAbi.cc_garment_desc;
import com.openmason.engine.abi.AppearanceAbi.cc_item_desc;
import com.openmason.engine.abi.CharacterAbi;

import java.lang.foreign.MemorySegment;

/**
 * FFM handles of {@code cenda/appearance.h} (OpenMason #162, part of CC ABI 1) and the .omchar archive-entry
 * accessors. Loaded from the same library as {@link CendaCharacter} and available exactly when it is.
 */
final class CendaAppearance {

    /** {@code cc_garment_desc}: 2 pointers, ref count (+pad), positions, vertex count (+pad), skin, flags, reserved. */
    static final long GARMENT_DESC_BYTES = cc_garment_desc.BYTES;
    /** {@code cc_item_desc}. */
    static final long ITEM_DESC_BYTES = cc_item_desc.BYTES;

    private CendaAppearance() {
    }

    /** Copies and frees a native {@code cc_bytes}; null on a null result. */
    static byte[] take(MemorySegment bytes) {
        if (bytes.equals(MemorySegment.NULL)) return null;
        try {
            long size = CharacterAbi.cc_bytes_size(bytes);
            MemorySegment data = CharacterAbi.cc_bytes_data(bytes);
            return data.reinterpret(size).toArray(java.lang.foreign.ValueLayout.JAVA_BYTE);
        } finally {
            CharacterAbi.cc_bytes_destroy(bytes);
        }
    }

    static void check(int rc, String what) {
        if (rc >= 0) return;
        String why = CendaCharacter.lastError();
        if (rc == -1 || rc == -2) throw new IllegalArgumentException(what + ": " + why);  // CC_ERR_ARG / CC_ERR_RANGE
        throw new IllegalStateException(what + " failed (" + rc + "): " + why);
    }
}
