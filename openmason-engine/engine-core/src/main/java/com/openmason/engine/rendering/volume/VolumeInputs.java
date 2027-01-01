package com.openmason.engine.rendering.volume;

import com.openmason.engine.abi.VolumeInputsAbi;
import com.openmason.engine.cenda.NativeApi;
import com.openmason.engine.rendering.CendaRender;
import java.util.function.ToLongFunction;
import java.util.function.Consumer;

import java.lang.foreign.AddressLayout;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;

/** The native volume inputs ({@code mason/volume_inputs.h}, {@code mvi_*}) as this package's classes call them. */
final class VolumeInputs {

    static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT;
    static final ValueLayout.OfLong I64 = ValueLayout.JAVA_LONG;
    static final ValueLayout.OfFloat F32 = ValueLayout.JAVA_FLOAT;
    static final AddressLayout ADDR = ValueLayout.ADDRESS;

    static final NativeApi API = VolumeInputsAbi.API;

    private VolumeInputs() {
    }

    /** Before an object that lives in GL is made; a context must be current. */
    static void requireGl() {
        API.require();
        CendaRender.requireGl();
    }

    static int check(int result) {
        if (result >= 0) return result;
        if (result == -1) throw new IllegalArgumentException(lastError());
        throw new IllegalStateException(lastError());
    }

    static MemorySegment made(MemorySegment object) {
        if (object.equals(MemorySegment.NULL)) throw new IllegalStateException(lastError());
        return object;
    }

    static MemorySegment live(MemorySegment object) {
        if (object == null) throw new IllegalStateException("closed");
        return object;
    }

    static void destroy(Consumer<MemorySegment> destroyer, MemorySegment object) {
        destroyer.accept(object);
    }

    static long gpuBytes(ToLongFunction<MemorySegment> bytes, MemorySegment object) {
        return bytes.applyAsLong(live(object));
    }

    private static String lastError() {
        return NativeApi.text(VolumeInputsAbi.mvi_last_error());
    }
}
