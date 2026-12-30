package com.openmason.engine.rendering.postfx;

import com.openmason.engine.cenda.NativeApi;

import java.lang.foreign.AddressLayout;
import java.lang.foreign.FunctionDescriptor;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;
import java.lang.invoke.MethodHandle;

/**
 * The FFM functions of {@code mason/post.h} ({@code mpo_*}), for {@link PostProcessingPipeline}, {@link RenderTarget},
 * {@link FullscreenQuad} and {@link Projections}.
 */
final class MasonPost {

    /** Must equal {@code MPO_ABI_VERSION} in post.h (build-kernels.sh greps this spelling). */
    static final int EXPECTED_ABI = 1;

    private static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT;
    private static final AddressLayout ADDR = ValueLayout.ADDRESS;

    static final NativeApi API = NativeApi.open("Mason post chain", "mpo_abi_version", EXPECTED_ABI);
    private static final MethodHandle LAST_ERROR = API.function("mpo_last_error", FunctionDescriptor.of(ADDR));

    static final MethodHandle PROJECTION = API.function("mpo_projection", FunctionDescriptor.of(I32, ADDR, ADDR, ADDR));

    static final MethodHandle TARGET_CREATE = API.function("mpo_target_create", FunctionDescriptor.of(ADDR, I32, I32, I32, I32));
    static final MethodHandle TARGET_DESTROY = API.function("mpo_target_destroy", FunctionDescriptor.ofVoid(ADDR));
    static final MethodHandle TARGET_RESIZE = API.function("mpo_target_resize", FunctionDescriptor.of(I32, ADDR, I32, I32));
    static final MethodHandle TARGET_BIND = API.function("mpo_target_bind", FunctionDescriptor.ofVoid(ADDR));
    static final MethodHandle TARGET_GET = API.function("mpo_target_get", FunctionDescriptor.of(I32, ADDR, ADDR));

    static final MethodHandle TRIANGLE_CREATE = API.function("mpo_triangle_create", FunctionDescriptor.of(ADDR));
    static final MethodHandle TRIANGLE_DESTROY = API.function("mpo_triangle_destroy", FunctionDescriptor.ofVoid(ADDR));
    static final MethodHandle TRIANGLE_DRAW = API.function("mpo_triangle_draw", FunctionDescriptor.ofVoid(ADDR));

    static final MethodHandle CREATE = API.function("mpo_create", FunctionDescriptor.of(ADDR, I32, I32, ADDR));
    static final MethodHandle DESTROY = API.function("mpo_destroy", FunctionDescriptor.ofVoid(ADDR));
    static final MethodHandle STACK = API.function("mpo_stack", FunctionDescriptor.of(ADDR, ADDR));
    static final MethodHandle RESIZE = API.function("mpo_resize", FunctionDescriptor.of(I32, ADDR, I32, I32));
    static final MethodHandle RESET_HISTORY = API.function("mpo_reset_history", FunctionDescriptor.ofVoid(ADDR));
    static final MethodHandle JITTER = API.function("mpo_jitter", FunctionDescriptor.of(I32, ADDR, ADDR));
    static final MethodHandle BEGIN_FRAME = API.function("mpo_begin_frame", FunctionDescriptor.of(I32, ADDR));
    static final MethodHandle AMBIENT_CAPTURE = API.function("mpo_ambient_capture", FunctionDescriptor.of(I32, ADDR, I32));
    static final MethodHandle AMBIENT_OCCLUSION = API.function("mpo_ambient_occlusion", FunctionDescriptor.of(I32, ADDR, ADDR));
    static final MethodHandle END_FRAME = API.function("mpo_end_frame", FunctionDescriptor.of(I32, ADDR, ADDR));

    private MasonPost() {
    }

    /** {@code result} unless it is an error. */
    static int checked(int result) throws Throwable {
        if (result < 0) throw failure();
        return result;
    }

    /** A new native object. */
    static MemorySegment made(MemorySegment created) throws Throwable {
        if (created.equals(MemorySegment.NULL)) throw failure();
        return created;
    }

    private static IllegalStateException failure() throws Throwable {
        return new IllegalStateException(NativeApi.text((MemorySegment) LAST_ERROR.invokeExact()));
    }
}
