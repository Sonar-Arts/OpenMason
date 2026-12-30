package com.openmason.engine.platform.window;

import com.openmason.engine.cenda.NativeApi;
import com.openmason.engine.platform.MasonPlatform;
import com.openmason.engine.util.EngineProperties;

import java.lang.foreign.Arena;

/**
 * Starts and stops the window system ({@code mpl_start}). On Linux that is Wayland on a Wayland desktop unless the NVIDIA driver crashes there;
 * {@code -Dopenmason.glfw.platform=auto|x11|wayland|headless|any} says otherwise. {@code -Dopenmason.gl.threaded=true} leaves the threaded mode of
 * NVIDIA's driver on.
 */
public final class DisplayBackend {

    private static final int POLICY_WAYLAND = 0;

    private DisplayBackend() {
    }

    /** @throws IllegalStateException when there is no display */
    public static void initialize() {
        initialize(EngineProperties.get("glfw.platform", "auto"));
    }

    /** No desktop: windows are framebuffers of the size asked for. */
    public static void initializeHeadless() {
        initialize("headless");
    }

    private static void initialize(String wanted) {
        MasonPlatform.API.require();
        try (Arena arena = Arena.ofConfined()) {
            int started = (int) MasonPlatform.START.invokeExact(POLICY_WAYLAND, arena.allocateFrom(wanted), EngineProperties.flag("gl.threaded") ? 1 : 0);
            if (started == 0) throw new IllegalStateException("No window system: " + MasonPlatform.lastError());
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** Stops it; windows that are still open close. */
    public static void terminate() {
        if (!MasonPlatform.API.available()) return;
        try {
            MasonPlatform.STOP.invokeExact();
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }
}
