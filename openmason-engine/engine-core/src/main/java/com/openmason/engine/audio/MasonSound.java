package com.openmason.engine.audio;

import com.openmason.engine.abi.SoundAbi;
import com.openmason.engine.abi.SoundAbi.msnd_sound;
import com.openmason.engine.abi.SoundAbi.msnd_stride;

import java.lang.foreign.AddressLayout;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;

/**
 * FFM symbols of Mason sound ({@code msnd_*}, contract in {@code mason/sound.h}, OpenMason #221). There is no Java
 * fallback: when the library is missing or fails its handshake, {@link SoundSystem} is silent; the reason is logged once.
 */
final class MasonSound {

    static final int DEVICE_DEFAULT = 0, DEVICE_OFFLINE = 2;
    static final int SOUND = SoundAbi.MSND_SOUND, MUSIC = SoundAbi.MSND_MUSIC;
    static final int LOOP = SoundAbi.MSND_LOOP, SPATIAL = SoundAbi.MSND_SPATIAL;
    static final int UNKNOWN = SoundAbi.MSND_UNKNOWN;
    static final int MASTER = 0, ENVIRONMENT = 1, MUSIC_VOLUME = 2, LOW_PASS = 3;
    /** {@code sizeof(msnd_sound)}, {@code sizeof(msnd_stride)}. */
    static final long SOUND_BYTES = msnd_sound.BYTES, STRIDE_BYTES = msnd_stride.BYTES;

    static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT;
    static final ValueLayout.OfLong I64 = ValueLayout.JAVA_LONG;
    static final ValueLayout.OfFloat F32 = ValueLayout.JAVA_FLOAT;
    static final ValueLayout.OfDouble F64 = ValueLayout.JAVA_DOUBLE;
    static final AddressLayout ADDR = ValueLayout.ADDRESS;

    private static final String FAILURE = SoundAbi.API.failure();

    private MasonSound() {
    }

    static boolean isAvailable() {
        return FAILURE == null;
    }

    static String unavailableReason() {
        return FAILURE;
    }

    static String lastError() {
        try {
            return text(SoundAbi.msnd_last_error());
        } catch (Throwable t) {
            return "unknown error";
        }
    }

    /** A native string, or null for NULL. */
    static String text(MemorySegment string) {
        return string.equals(MemorySegment.NULL) ? null : string.reinterpret(Long.MAX_VALUE).getString(0);
    }

    static RuntimeException rethrow(Throwable t) {
        if (t instanceof RuntimeException r) return r;
        if (t instanceof Error e) throw e;
        return new IllegalStateException(t);
    }
}
