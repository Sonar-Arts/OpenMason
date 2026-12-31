package com.openmason.engine.platform.window;

import com.openmason.engine.cenda.NativeApi;
import com.openmason.engine.platform.MasonPlatform;
import com.openmason.engine.platform.abi.PlatformAbi;

import java.lang.foreign.Arena;

/** The system's clipboard ({@code mpl_clipboard}). Without a window it reads as empty and takes nothing. */
public final class Clipboard {

    private Clipboard() {
    }

    public static String read() {
        if (!MasonPlatform.API.available()) return "";
        return NativeApi.text(PlatformAbi.mpl_clipboard());
    }

    public static void write(String text) {
        if (text == null || !MasonPlatform.API.available()) return;
        try (Arena arena = Arena.ofConfined()) {
            PlatformAbi.mpl_set_clipboard(arena.allocateFrom(text));
        }
    }
}
