package com.openmason.engine.ui.paint;

import com.openmason.engine.ui.abi.PaintAbi;

import java.lang.foreign.AddressLayout;
import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;

/** What the callers of {@link PaintAbi} (mason/paint.h) share: how its errors are thrown, and bytes and strings going over. */
final class Mp {

    static final ValueLayout.OfByte I8 = ValueLayout.JAVA_BYTE;
    static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT;
    static final ValueLayout.OfFloat F32 = ValueLayout.JAVA_FLOAT;
    static final AddressLayout ADDR = ValueLayout.ADDRESS;

    /** Why the library is unusable, or null. */
    static final String FAILURE = PaintAbi.API.failure();

    private Mp() {
    }

    /** A call's result; throws when it is an {@code MP_ERR_*}. */
    static long checked(long rc) {
        if (rc == -1) {
            throw new IllegalArgumentException(lastError());
        }
        if (rc < 0) {
            throw new IllegalStateException(lastError());
        }
        return rc;
    }

    /** Makes an object from bytes: the new object, or NULL ({@link #lastError} says why). */
    @FunctionalInterface
    interface FromBytes {
        MemorySegment make(MemorySegment bytes, long length);
    }

    /** The same with an {@code int32_t} length. */
    @FunctionalInterface
    interface FromBytes32 {
        MemorySegment make(MemorySegment bytes, int length);
    }

    static MemorySegment withBytes(byte[] data, FromBytes constructor) {
        try (Arena arena = Arena.ofConfined()) {
            return constructor.make(copy(arena, data), data.length);
        }
    }

    static MemorySegment withBytes32(byte[] data, FromBytes32 constructor) {
        try (Arena arena = Arena.ofConfined()) {
            return constructor.make(copy(arena, data), data.length);
        }
    }

    static MemorySegment copy(Arena arena, byte[] data) {
        MemorySegment out = arena.allocate(Math.max(1, data.length));
        MemorySegment.copy(data, 0, out, I8, 0, data.length);
        return out;
    }

    static String lastError() {
        return string(PaintAbi.mp_last_error());
    }

    static String string(MemorySegment cString) {
        return cString.equals(MemorySegment.NULL) ? "" : cString.reinterpret(Long.MAX_VALUE).getString(0);
    }
}
