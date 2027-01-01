package com.openmason.engine.rendering.particles;

import com.openmason.engine.abi.ParticlesAbi;
import com.openmason.engine.cenda.NativeApi;

import java.io.IOException;
import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;
import java.nio.charset.StandardCharsets;
import java.util.function.Consumer;

/** What the classes over {@code mason/particles.h} share: failures as exceptions, bytes and handles. */
final class ParticleApi {

    private ParticleApi() {
    }

    /** @throws IllegalStateException when the native library is missing or another version */
    static void require() {
        ParticlesAbi.API.require();
    }

    /** {@code result}, or what a negative one means as an exception. */
    static int check(int result) {
        if (result < 0) throw failure(result);
        return result;
    }

    /** {@code made}, or why it is NULL as an exception. */
    static MemorySegment made(MemorySegment made) {
        if (made.address() == 0) throw failure(ParticlesAbi.mfx_last_code());
        return made;
    }

    private static RuntimeException failure(int code) {
        String why = lastError();
        return code == ParticlesAbi.MFX_ERR_INVALID || code == ParticlesAbi.MFX_ERR_ARG
                ? new IllegalArgumentException(why) : new IllegalStateException(why);
    }

    private static String lastError() {
        return NativeApi.text(ParticlesAbi.mfx_last_error());
    }

    /** {@code made} for files: whatever is wrong with one is an {@link IOException}. */
    static MemorySegment opened(MemorySegment made) throws IOException {
        if (made.address() == 0) throw new IOException(lastError());
        return made;
    }

    /** What is in {@code mfx_bytes}, which are freed. */
    static byte[] take(MemorySegment bytes) {
        made(bytes);
        try {
            long size = ParticlesAbi.mfx_bytes_size(bytes);
            return size == 0 ? new byte[0] : ParticlesAbi.mfx_bytes_data(bytes).reinterpret(size).toArray(ValueLayout.JAVA_BYTE);
        } finally {
            ParticlesAbi.mfx_bytes_free(bytes);
        }
    }

    static String text(byte[] utf8) {
        return new String(utf8, StandardCharsets.UTF_8);
    }

    /**
     * {@code made} as a segment that {@code destroy} frees with {@code arena}: an automatic one, so once nothing refers to
     * it any more. For what holds no GL objects: it may run on any thread.
     */
    static MemorySegment owned(MemorySegment made, Arena arena, Consumer<MemorySegment> destroy) {
        return made(made).reinterpret(Long.MAX_VALUE, arena, destroy);
    }
}
