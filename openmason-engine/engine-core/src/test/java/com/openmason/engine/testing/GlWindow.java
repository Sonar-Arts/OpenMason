package com.openmason.engine.testing;

import com.openmason.engine.cenda.NativeApi;
import com.openmason.engine.cenda.NativeLibraryLocator;
import org.lwjgl.opengl.GL;

import java.lang.foreign.Arena;
import java.lang.foreign.FunctionDescriptor;
import java.lang.foreign.MemorySegment;
import java.util.List;

import static java.lang.foreign.ValueLayout.ADDRESS;
import static java.lang.foreign.ValueLayout.JAVA_INT;

/**
 * A hidden window with a GL context for the opt-in rendering tests. This module comes before the one that binds windows (engine-platform), so
 * it asks {@code libmason_platform} itself.
 */
public final class GlWindow implements AutoCloseable {

    private static final NativeApi API = NativeApi.open("Mason platform", "mpl_abi_version", 1,
        new NativeLibraryLocator.Spec("mason_platform", "mason.platform.path", "MASON_PLATFORM_PATH", List.of("../cenda/build/release/native/platform/"), null));

    private static final int COMPATIBILITY = 1, FORWARD = 2, HIDDEN = 8;

    private GlWindow() {
    }

    public static GlWindow open(int width, int height) {
        return open(width, height, 3, FORWARD, "any");
    }

    /** With GL {@code major}.3. */
    public static GlWindow open(int width, int height, int major) {
        return open(width, height, major, FORWARD, "any");
    }

    /** With what GL had before 3.0, to compare with. */
    public static GlWindow compatibility(int width, int height) {
        return open(width, height, 3, COMPATIBILITY, "any");
    }

    /** Without a desktop. */
    public static GlWindow headless(int width, int height) {
        return open(width, height, 3, FORWARD, "headless");
    }

    private static GlWindow open(int width, int height, int major, int profile, String system) {
        API.require();
        try (Arena arena = Arena.ofConfined()) {
            int started = (int) API.function("mpl_start", FunctionDescriptor.of(JAVA_INT, JAVA_INT, ADDRESS, JAVA_INT)).invokeExact(0, arena.allocateFrom(system), 1);
            if (started == 0) throw new IllegalStateException("no display");
            MemorySegment d = arena.allocate(72, 8);
            d.set(ADDRESS, 0, arena.allocateFrom("GL test"));
            d.set(JAVA_INT, 16, width);
            d.set(JAVA_INT, 20, height);
            d.set(JAVA_INT, 40, major);
            d.set(JAVA_INT, 44, 3);
            d.set(JAVA_INT, 48, profile | HIDDEN);
            MemorySegment window = (MemorySegment) API.function("mpl_window_create", FunctionDescriptor.of(ADDRESS, ADDRESS)).invokeExact(d);
            if (window.equals(MemorySegment.NULL)) throw new IllegalStateException("no GL " + major + ".3 context");
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
        GL.createCapabilities();
        return new GlWindow();
    }

    @Override
    public void close() {
        GL.setCapabilities(null);
        try {
            API.function("mpl_stop", FunctionDescriptor.ofVoid()).invokeExact();
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }
}
