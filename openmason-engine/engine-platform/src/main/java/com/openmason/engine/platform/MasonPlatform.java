package com.openmason.engine.platform;

import com.openmason.engine.cenda.NativeApi;
import com.openmason.engine.platform.abi.PlatformAbi;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.lang.foreign.AddressLayout;
import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;

/**
 * The {@code mpl_*} functions of {@code mason/platform.h} in {@code libmason_platform}, a library of its own: a server never loads it. Not
 * exported; hosts use the packages beside this one.
 */
public final class MasonPlatform {

    private static final Logger LOGGER = LoggerFactory.getLogger(MasonPlatform.class);

    public static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT;
    public static final ValueLayout.OfLong I64 = ValueLayout.JAVA_LONG;
    public static final ValueLayout.OfFloat F32 = ValueLayout.JAVA_FLOAT;
    public static final ValueLayout.OfDouble F64 = ValueLayout.JAVA_DOUBLE;
    public static final AddressLayout ADDR = ValueLayout.ADDRESS;

    public static final NativeApi API = PlatformAbi.API;

    static {
        if (API.available()) {
            PlatformAbi.mpl_set_log(PlatformAbi.mpl_log.pointer(MasonPlatform::log, Arena.global()));
        }
    }

    private MasonPlatform() {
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
        return NativeApi.text(PlatformAbi.mpl_last_error());
    }
}
