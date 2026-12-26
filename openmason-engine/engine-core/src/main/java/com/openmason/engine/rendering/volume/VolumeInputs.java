package com.openmason.engine.rendering.volume;

import com.openmason.engine.cenda.NativeApi;
import com.openmason.engine.rendering.CendaRender;

import java.lang.foreign.AddressLayout;
import java.lang.foreign.FunctionDescriptor;
import java.lang.foreign.MemoryLayout;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;
import java.lang.invoke.MethodHandle;

/** The native volume inputs ({@code mason/volume_inputs.h}, {@code mvi_*}) as this package's classes call them. */
final class VolumeInputs {

    /** Must equal {@code MVI_ABI_VERSION} in volume_inputs.h (build-kernels.sh greps this spelling). */
    static final int EXPECTED_ABI = 1;

    static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT;
    static final ValueLayout.OfLong I64 = ValueLayout.JAVA_LONG;
    static final ValueLayout.OfFloat F32 = ValueLayout.JAVA_FLOAT;
    static final AddressLayout ADDR = ValueLayout.ADDRESS;

    static final NativeApi API = NativeApi.open("Mason volume inputs", "mvi_abi_version", EXPECTED_ABI);
    private static final MethodHandle LAST_ERROR = API.function("mvi_last_error", FunctionDescriptor.of(ADDR));

    private VolumeInputs() {
    }

    /** A function that returns a status or a count. */
    static MethodHandle status(String name, MemoryLayout... parameters) {
        return API.function(name, FunctionDescriptor.of(I32, parameters));
    }

    static MethodHandle bytes(String name) {
        return API.function(name, FunctionDescriptor.of(I64, ADDR));
    }

    static MethodHandle maker(String name, MemoryLayout... parameters) {
        return API.function(name, FunctionDescriptor.of(ADDR, parameters));
    }

    static MethodHandle destroyer(String name) {
        return API.function(name, FunctionDescriptor.ofVoid(ADDR));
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

    static void destroy(MethodHandle destroyer, MemorySegment object) {
        try {
            destroyer.invokeExact(object);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    static long gpuBytes(MethodHandle bytes, MemorySegment object) {
        try {
            return (long) bytes.invokeExact(live(object));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    private static String lastError() {
        try {
            return NativeApi.text((MemorySegment) LAST_ERROR.invokeExact());
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }
}
