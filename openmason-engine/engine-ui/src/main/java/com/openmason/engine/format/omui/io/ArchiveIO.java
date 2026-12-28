package com.openmason.engine.format.omui.io;

import com.openmason.engine.format.omui.ArchiveLimits;
import com.openmason.engine.format.omui.UiBytes;
import com.openmason.engine.format.omui.UiDiagnostics;
import com.openmason.engine.format.omui.UiFormatException;

import java.util.Map;

/** The ZIP container of UI archives (wire contract section 2): native ({@code ui_author/src/entries.cpp}). */
public final class ArchiveIO {

    private ArchiveIO() {
    }

    /** The entries in archive order; null, with the reasons in {@code diagnostics}, when it is refused. */
    public static Map<String, byte[]> read(byte[] archive, ArchiveLimits limits, UiDiagnostics diagnostics) {
        try {
            return NativeAuthor.call(WireTypes.BYTES_BY_NAME, "zip_read", archive, limits.wire(), "");
        } catch (UiFormatException e) {
            diagnostics.addAll(e.diagnostics());
            return null;
        }
    }

    /**
     * Canonical archive bytes, a function of the entries alone.
     *
     * @throws IllegalArgumentException for names no archive can hold together
     */
    public static byte[] write(Map<String, UiBytes> entries) {
        return NativeAuthor.ask(byte[].class, "zip_write", entries);
    }
}
