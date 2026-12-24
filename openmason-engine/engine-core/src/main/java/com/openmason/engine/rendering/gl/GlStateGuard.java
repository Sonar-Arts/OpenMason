package com.openmason.engine.rendering.gl;

import com.openmason.engine.cenda.NativeApi;

import java.lang.foreign.FunctionDescriptor;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;
import java.lang.invoke.MethodHandle;

/**
 * The native passes' GL state guard: the FFM binding of {@code mason/gl_state.h} ({@code mgs_*}). With it on, every
 * native pass reads the GL state back at both ends and reports what it left changed beyond its contract. It stalls the
 * driver: for debugging and tests.
 *
 * <p>{@code -Dopenmason.gl.stateguard=true} turns it on once GL is loaded, next to the guard over the host's own passes
 * ({@link com.openmason.engine.rendering.frame.FrameGraph}, which logs both).
 */
public final class GlStateGuard {

    /** Must equal {@code MGS_ABI_VERSION} in gl_state.h (build-kernels.sh greps this spelling). */
    static final int EXPECTED_ABI = 1;

    /** {@code -Dopenmason.gl.stateguard=true}. */
    public static final boolean ENABLED = Boolean.getBoolean("openmason.gl.stateguard");

    private static final NativeApi API = NativeApi.open("Mason GL state guard", "mgs_abi_version", EXPECTED_ABI);
    private static final MethodHandle GUARD = API.function("mgs_guard",
        FunctionDescriptor.of(ValueLayout.JAVA_INT, ValueLayout.JAVA_INT));
    private static final MethodHandle CHECKED = API.function("mgs_checked", FunctionDescriptor.of(ValueLayout.JAVA_LONG));
    private static final MethodHandle REPORT = API.function("mgs_report", FunctionDescriptor.of(ValueLayout.ADDRESS));

    private GlStateGuard() {
    }

    /** On or off, from the next native pass. GL thread, as every call here. */
    public static void enable(boolean on) {
        API.require();
        try {
            int ignored = (int) GUARD.invokeExact(on ? 1 : 0);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** Native passes checked since the library loaded. */
    public static long checked() {
        API.require();
        try {
            return (long) CHECKED.invokeExact();
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** What native passes left changed since the last call, one line per pass; empty when nothing. */
    public static String report() {
        API.require();
        try {
            return NativeApi.text((MemorySegment) REPORT.invokeExact());
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }
}
