package com.openmason.engine.platform.window;

import com.openmason.engine.cenda.NativeApi;
import com.openmason.engine.platform.MasonPlatform;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;

/** The system's clipboard ({@code mpl_clipboard}). Without a window it reads as empty and takes nothing. */
public final class Clipboard {

    private Clipboard() {
    }

    public static String read() {
        if (!MasonPlatform.API.available()) return "";
        try {
            return NativeApi.text((MemorySegment) MasonPlatform.CLIPBOARD.invokeExact());
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    public static void write(String text) {
        if (text == null || !MasonPlatform.API.available()) return;
        try (Arena arena = Arena.ofConfined()) {
            MasonPlatform.SET_CLIPBOARD.invokeExact(arena.allocateFrom(text));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }
}
