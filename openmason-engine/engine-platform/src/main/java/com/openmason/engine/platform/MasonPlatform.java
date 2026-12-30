package com.openmason.engine.platform;

import com.openmason.engine.cenda.NativeApi;
import com.openmason.engine.cenda.NativeLibraryLocator;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.lang.foreign.AddressLayout;
import java.lang.foreign.Arena;
import java.lang.foreign.FunctionDescriptor;
import java.lang.foreign.Linker;
import java.lang.foreign.MemoryLayout;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;
import java.lang.invoke.MethodHandle;
import java.lang.invoke.MethodHandles;
import java.lang.invoke.MethodType;
import java.util.List;

/**
 * The {@code mpl_*} functions of {@code mason/platform.h} in {@code libmason_platform}, a library of its own: a server never loads it. Not
 * exported; hosts use the packages beside this one.
 */
public final class MasonPlatform {

    private static final Logger LOGGER = LoggerFactory.getLogger(MasonPlatform.class);

    /** Must equal {@code MPL_ABI_VERSION} in platform.h (build-kernels.sh greps this spelling). */
    static final int EXPECTED_ABI = 1;

    public static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT;
    public static final ValueLayout.OfLong I64 = ValueLayout.JAVA_LONG;
    public static final ValueLayout.OfFloat F32 = ValueLayout.JAVA_FLOAT;
    public static final ValueLayout.OfDouble F64 = ValueLayout.JAVA_DOUBLE;
    public static final AddressLayout ADDR = ValueLayout.ADDRESS;

    /** {@code -Dmason.platform.path}, {@code MASON_PLATFORM_PATH}, the build folders, then the copy in this module's jar. */
    private static final NativeLibraryLocator.Spec LIBRARY = new NativeLibraryLocator.Spec(
        "mason_platform", "mason.platform.path", "MASON_PLATFORM_PATH",
        List.of(
            "openmason-engine/cenda/build/release/native/platform/",
            "openmason-engine/cenda/build/debug/native/platform/",
            // an engine module's own directory (openmason-engine/engine-*)
            "../cenda/build/release/native/platform/",
            "../cenda/build/debug/native/platform/"),
        resource -> MasonPlatform.class.getResourceAsStream("/" + resource));

    public static final NativeApi API = NativeApi.open("Mason platform", "mpl_abi_version", EXPECTED_ABI, LIBRARY);

    public static final MethodHandle START = of("mpl_start", I32, I32, ADDR, I32);
    public static final MethodHandle STOP = nothing("mpl_stop");
    public static final MethodHandle LAST_ERROR = of("mpl_last_error", ADDR);

    public static final MethodHandle WINDOW_CREATE = of("mpl_window_create", ADDR, ADDR);
    public static final MethodHandle WINDOW_DESTROY = nothing("mpl_window_destroy", ADDR);
    public static final MethodHandle WINDOW_STATE = of("mpl_window_get_state", ADDR, ADDR);
    public static final MethodHandle WINDOW_SIZE = nothing("mpl_window_size", ADDR, ADDR, ADDR);
    public static final MethodHandle WINDOW_RESIZE = nothing("mpl_window_resize", ADDR, I32, I32);
    public static final MethodHandle WINDOW_SYNC = nothing("mpl_window_sync", ADDR);
    public static final MethodHandle WINDOW_CLOSE = nothing("mpl_window_close", ADDR, I32);
    public static final MethodHandle WINDOW_ASK_TO_CLOSE = nothing("mpl_window_ask_to_close", ADDR, I32);
    public static final MethodHandle WINDOW_SWAP_INTERVAL = nothing("mpl_window_swap_interval", ADDR, I32);
    public static final MethodHandle WINDOW_IS_CURRENT = of("mpl_window_is_current", I32, ADDR);
    public static final MethodHandle WINDOW_MAKE_CURRENT = nothing("mpl_window_make_current", ADDR);

    public static final MethodHandle POLL = nothing("mpl_poll");
    public static final MethodHandle NEXT = of("mpl_next", I32, ADDR);
    public static final MethodHandle LAYOUT_KEY = of("mpl_layout_key", I32, I32, I32);

    public static final MethodHandle CAPTURE = nothing("mpl_capture", ADDR, I32);
    public static final MethodHandle CAPTURE_PAUSE = nothing("mpl_capture_pause", ADDR);
    public static final MethodHandle LOOK_SKIP = nothing("mpl_look_skip", ADDR);
    public static final MethodHandle LOOK_MOVE = of("mpl_look_move", I32, ADDR, F64, F64, I32, F32, ADDR, ADDR);

    public static final MethodHandle CLIPBOARD = of("mpl_clipboard", ADDR);
    public static final MethodHandle SET_CLIPBOARD = nothing("mpl_set_clipboard", ADDR);
    public static final MethodHandle PADS_POLL = of("mpl_pads_poll", I32, ADDR);

    public static final MethodHandle FRAME_BEGIN = of("mpl_frame_begin", I32, ADDR, ADDR);
    public static final MethodHandle FRAME_DELTA = of("mpl_frame_delta", F32, ADDR);
    public static final MethodHandle FRAME_END = nothing("mpl_frame_end", ADDR, ADDR, I64);
    public static final MethodHandle FRAME_BUDGET = of("mpl_frame_budget", I64, I32, I32, I32);

    static {
        if (API.available()) {
            try {
                MethodHandle log = MethodHandles.lookup().findStatic(MasonPlatform.class, "log", MethodType.methodType(void.class, int.class, MemorySegment.class));
                nothing("mpl_set_log", ADDR).invokeExact(
                    Linker.nativeLinker().upcallStub(log, FunctionDescriptor.ofVoid(I32, ADDR), Arena.global()));
            } catch (Throwable t) {
                throw NativeApi.rethrow(t);
            }
        }
    }

    private MasonPlatform() {
    }

    private static MethodHandle of(String name, MemoryLayout result, MemoryLayout... args) {
        return API.function(name, FunctionDescriptor.of(result, args));
    }

    private static MethodHandle nothing(String name, MemoryLayout... args) {
        return API.function(name, FunctionDescriptor.ofVoid(args));
    }

    /** What the native side has to say. The driver's errors come while the GL call runs, so the stack shows which one it was. */
    private static void log(int level, MemorySegment address) {
        String text = NativeApi.text(address);
        switch (level) {
            case 0 -> LOGGER.debug("[Display] {}", text);
            case 1 -> LOGGER.info("[Display] {}", text);
            case 2 -> LOGGER.warn("[Display] {}", text);
            default -> new Throwable("[gldebug] " + text).printStackTrace(System.err);
        }
    }

    public static String lastError() {
        try {
            return NativeApi.text((MemorySegment) LAST_ERROR.invokeExact());
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }
}
