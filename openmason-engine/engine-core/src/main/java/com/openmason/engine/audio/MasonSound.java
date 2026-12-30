package com.openmason.engine.audio;

import com.openmason.engine.cenda.CendaKernels;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.lang.foreign.AddressLayout;
import java.lang.foreign.Arena;
import java.lang.foreign.FunctionDescriptor;
import java.lang.foreign.Linker;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.SymbolLookup;
import java.lang.foreign.ValueLayout;
import java.lang.invoke.MethodHandle;
import java.nio.file.Path;

/**
 * FFM symbols of Mason sound ({@code msnd_*}, contract in {@code mason/sound.h}, OpenMason #221). There is no Java
 * fallback: when the library is missing or fails its handshake, {@link SoundSystem} is silent; the reason is logged once.
 */
final class MasonSound {

    private static final Logger LOGGER = LoggerFactory.getLogger(MasonSound.class);

    /** Must equal {@code MSND_ABI_VERSION} in sound.h (build-kernels.sh greps this spelling). */
    static final int EXPECTED_ABI = 1;

    static final int DEVICE_DEFAULT = 0, DEVICE_OFFLINE = 2;
    static final int SOUND = 0, MUSIC = 1;
    static final int LOOP = 1, SPATIAL = 2;
    static final int UNKNOWN = -6;
    static final int MASTER = 0, ENVIRONMENT = 1, MUSIC_VOLUME = 2, LOW_PASS = 3;
    /** {@code sizeof(msnd_sound)}, {@code sizeof(msnd_stride)}. */
    static final long SOUND_BYTES = 56, STRIDE_BYTES = 24;

    static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT;
    static final ValueLayout.OfLong I64 = ValueLayout.JAVA_LONG;
    static final ValueLayout.OfFloat F32 = ValueLayout.JAVA_FLOAT;
    static final ValueLayout.OfDouble F64 = ValueLayout.JAVA_DOUBLE;
    static final AddressLayout ADDR = ValueLayout.ADDRESS;

    private static final String FAILURE;
    private static final MethodHandle LAST_ERROR;
    static final MethodHandle CREATE, DESTROY, OPEN, CLOSE, IS_OPEN, UPDATE, WARNING, SUMMARY, LOAD, IS_LOADED, PLAY, STOP,
        LOOP_VOLUME, DEFINE, DEFINE_NEXT, DEFINE_SAMPLE, PLAY_EVENT, FORGET, DELAY, DELAY_DUE, DELAY_CLEAR, EMITTER_ADD,
        EMITTERS_UPDATE, EMITTERS, STRIDE_LENGTH, STRIDE_VOLUME, STRIDE_INIT, STRIDE_UPDATE, MUSIC_PLAY, MUSIC_STOP,
        MUSIC_PLAYING, MUSIC_PLAYLIST, MUSIC_ENABLE, MUSIC_ENABLED, MUSIC_UPDATE, MUSIC_PRELOAD, MUSIC_SCENE, LISTENER,
        SET_VOLUME, RENDER;

    static {
        String failure = null;
        SymbolLookup lookup = null;
        try {
            Path lib = CendaKernels.libraryPath().orElse(null);
            if (lib == null) {
                failure = "Open Mason native library not found (searched -Dcenda.kernels.path, CENDA_KERNELS_PATH, the "
                    + "build folders and the copy packaged in engine-core); build it with openmason-engine/cenda/build-kernels.sh";
            } else {
                lookup = SymbolLookup.libraryLookup(lib, Arena.global());
                int have = (int) Linker.nativeLinker().downcallHandle(
                    lookup.find("msnd_abi_version").orElseThrow(
                        () -> new IllegalStateException("library has no sound system (msnd_abi_version missing)")),
                    FunctionDescriptor.of(I32)).invokeExact();
                if (have != EXPECTED_ABI) {
                    failure = "Mason sound at " + lib + " has ABI " + have + " (expected " + EXPECTED_ABI
                        + "); rebuild with openmason-engine/cenda/build-kernels.sh";
                    lookup = null;
                }
            }
        } catch (Throwable t) {
            failure = "Mason sound failed to load: " + t;
            lookup = null;
        }
        FAILURE = failure;
        if (failure != null) LOGGER.error("Audio disabled: {}", failure);
        Linker.Option brief = Linker.Option.critical(false); // takes no lock
        LAST_ERROR = handle(lookup, "msnd_last_error", FunctionDescriptor.of(ADDR));
        CREATE = handle(lookup, "msnd_create", FunctionDescriptor.of(ADDR));
        DESTROY = handle(lookup, "msnd_destroy", FunctionDescriptor.ofVoid(ADDR));
        OPEN = handle(lookup, "msnd_open", FunctionDescriptor.of(I32, ADDR, I32, I32));
        CLOSE = handle(lookup, "msnd_close", FunctionDescriptor.ofVoid(ADDR));
        IS_OPEN = handle(lookup, "msnd_is_open", FunctionDescriptor.of(I32, ADDR));
        UPDATE = handle(lookup, "msnd_update", FunctionDescriptor.of(I32, ADDR));
        WARNING = handle(lookup, "msnd_warning", FunctionDescriptor.of(I32, ADDR, ADDR, I32));
        SUMMARY = handle(lookup, "msnd_summary", FunctionDescriptor.of(I32, ADDR, ADDR, I32));
        LOAD = handle(lookup, "msnd_load", FunctionDescriptor.of(I32, ADDR, ADDR, I32, ADDR, I64));
        IS_LOADED = handle(lookup, "msnd_is_loaded", FunctionDescriptor.of(I32, ADDR, ADDR, I32));
        PLAY = handle(lookup, "msnd_play", FunctionDescriptor.of(I64, ADDR, ADDR, I32, I32, I32, F32, F32, F32, F32, F32));
        STOP = handle(lookup, "msnd_stop", FunctionDescriptor.of(I32, ADDR, I64, F32));
        LOOP_VOLUME = handle(lookup, "msnd_loop", FunctionDescriptor.of(I32, ADDR, ADDR, F32));
        DEFINE = handle(lookup, "msnd_define", FunctionDescriptor.of(I32, ADDR, ADDR, ADDR, ADDR, I32));
        DEFINE_NEXT = handle(lookup, "msnd_define_next", FunctionDescriptor.of(I32, ADDR, I32));
        DEFINE_SAMPLE = handle(lookup, "msnd_define_sample", FunctionDescriptor.of(I32, ADDR, I32, ADDR, I64));
        PLAY_EVENT = handle(lookup, "msnd_play_event", FunctionDescriptor.of(I32, ADDR, ADDR, ADDR, I32, F32, F32, F32, F32));
        FORGET = handle(lookup, "msnd_forget", FunctionDescriptor.of(I32, ADDR, ADDR));
        DELAY = handle(lookup, "msnd_delay", FunctionDescriptor.of(I32, ADDR, F64, F64, F64, ADDR, F32, F32));
        DELAY_DUE = handle(lookup, "msnd_delay_due", FunctionDescriptor.of(I32, ADDR, F64));
        DELAY_CLEAR = handle(lookup, "msnd_delay_clear", FunctionDescriptor.of(I32, ADDR));
        EMITTER_ADD = handle(lookup, "msnd_emitter_add", FunctionDescriptor.of(I32, ADDR, ADDR, F32, F32, F32, F32, F32));
        EMITTERS_UPDATE = handle(lookup, "msnd_emitters_update", FunctionDescriptor.of(I32, ADDR, F32, F64, F64, F64));
        EMITTERS = handle(lookup, "msnd_emitters", FunctionDescriptor.of(I32, ADDR, ADDR, I32));
        STRIDE_LENGTH = handle(lookup, "msnd_stride_length", FunctionDescriptor.of(F32, F32), brief);
        STRIDE_VOLUME = handle(lookup, "msnd_stride_volume", FunctionDescriptor.of(F32, F32), brief);
        STRIDE_INIT = handle(lookup, "msnd_stride_init", FunctionDescriptor.of(I32, ADDR, F32), brief);
        STRIDE_UPDATE = handle(lookup, "msnd_stride_update", FunctionDescriptor.of(I32, ADDR, F32, F32, I32, I32), brief);
        MUSIC_PLAY = handle(lookup, "msnd_music_play", FunctionDescriptor.of(I32, ADDR, ADDR));
        MUSIC_STOP = handle(lookup, "msnd_music_stop", FunctionDescriptor.of(I32, ADDR));
        MUSIC_PLAYING = handle(lookup, "msnd_music_playing", FunctionDescriptor.of(I32, ADDR));
        MUSIC_PLAYLIST = handle(lookup, "msnd_music_playlist", FunctionDescriptor.of(I32, ADDR, ADDR, ADDR, I32));
        MUSIC_ENABLE = handle(lookup, "msnd_music_enable", FunctionDescriptor.of(I32, ADDR, I32));
        MUSIC_ENABLED = handle(lookup, "msnd_music_enabled", FunctionDescriptor.of(I32, ADDR));
        MUSIC_UPDATE = handle(lookup, "msnd_music_update", FunctionDescriptor.of(I32, ADDR, ADDR, ADDR, ADDR));
        MUSIC_PRELOAD = handle(lookup, "msnd_music_preload", FunctionDescriptor.of(I32, ADDR, ADDR, ADDR, ADDR));
        MUSIC_SCENE = handle(lookup, "msnd_music_scene", FunctionDescriptor.of(ADDR, ADDR));
        LISTENER = handle(lookup, "msnd_listener", FunctionDescriptor.of(I32, ADDR, ADDR));
        SET_VOLUME = handle(lookup, "msnd_set_volume", FunctionDescriptor.of(I32, ADDR, I32, F32));
        RENDER = handle(lookup, "msnd_render", FunctionDescriptor.of(I32, ADDR, ADDR, I32));
    }

    private MasonSound() {
    }

    private static MethodHandle handle(SymbolLookup lookup, String name, FunctionDescriptor fd, Linker.Option... options) {
        if (lookup == null) return null;
        return lookup.find(name).map(symbol -> Linker.nativeLinker().downcallHandle(symbol, fd, options))
            .orElseThrow(() -> new IllegalStateException("sound symbol missing: " + name));
    }

    static boolean isAvailable() {
        return FAILURE == null;
    }

    static String unavailableReason() {
        return FAILURE;
    }

    static String lastError() {
        try {
            return text((MemorySegment) LAST_ERROR.invokeExact());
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
