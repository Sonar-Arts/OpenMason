package com.openmason.engine.rendering.model.draw;

import com.openmason.engine.cenda.NativeApi;
import com.openmason.engine.rendering.CendaRender;
import org.joml.Matrix4fc;
import org.joml.Vector3fc;

import java.lang.foreign.AddressLayout;
import java.lang.foreign.FunctionDescriptor;
import java.lang.foreign.MemoryLayout;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;
import java.lang.invoke.MethodHandle;

/** The native model drawing API ({@code mason/model_draw.h}, {@code mmd_*}) as this package's classes call it. */
final class ModelDraw {

    /** Must equal {@code MMD_ABI_VERSION} in model_draw.h (build-kernels.sh greps this spelling). */
    static final int EXPECTED_ABI = 1;

    static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT;
    static final ValueLayout.OfLong I64 = ValueLayout.JAVA_LONG;
    static final ValueLayout.OfFloat F32 = ValueLayout.JAVA_FLOAT;
    static final ValueLayout.OfShort I16 = ValueLayout.JAVA_SHORT;
    static final AddressLayout ADDR = ValueLayout.ADDRESS;

    static final NativeApi API = NativeApi.open("Mason model drawing", "mmd_abi_version", EXPECTED_ABI);
    private static final MethodHandle LAST_ERROR = API.function("mmd_last_error", FunctionDescriptor.of(ADDR));

    private static boolean glReady;

    private ModelDraw() {
    }

    /** A function that returns a status or a count. */
    static MethodHandle status(String name, MemoryLayout... parameters) {
        return API.function(name, FunctionDescriptor.of(I32, parameters));
    }

    static MethodHandle maker(String name, MemoryLayout... parameters) {
        return API.function(name, FunctionDescriptor.of(ADDR, parameters));
    }

    static MethodHandle destroyer(String name) {
        return API.function(name, FunctionDescriptor.ofVoid(ADDR));
    }

    /** Before the first call that uses GL; a context must be current. */
    static void requireGl() {
        if (glReady) return;
        CendaRender.requireGl();
        glReady = true;
    }

    /** A negative result is what the caller got wrong ({@code MMD_ERR_ARG}) or could not be done. */
    static int check(int result) {
        if (result >= 0) return result;
        if (result == -1) throw new IllegalArgumentException(lastError());
        throw new IllegalStateException(lastError());
    }

    static MemorySegment made(MemorySegment object) {
        if (object.equals(MemorySegment.NULL)) throw new IllegalArgumentException(lastError());
        return object;
    }

    static String lastError() {
        try {
            return NativeApi.text((MemorySegment) LAST_ERROR.invokeExact());
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** Column-major, as GL takes it. */
    static void put(MemorySegment out, long offset, Matrix4fc m) {
        for (int c = 0; c < 4; c++) {
            for (int r = 0; r < 4; r++) out.set(F32, offset + (c * 4L + r) * 4, m.get(c, r));
        }
    }

    static void put(MemorySegment out, long offset, Vector3fc v) {
        out.set(F32, offset, v.x());
        out.set(F32, offset + 4, v.y());
        out.set(F32, offset + 8, v.z());
    }
}
