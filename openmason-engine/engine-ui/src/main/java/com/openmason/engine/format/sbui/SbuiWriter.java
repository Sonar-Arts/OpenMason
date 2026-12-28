package com.openmason.engine.format.sbui;

import com.openmason.engine.format.omui.UiFormatException;
import com.openmason.engine.format.omui.io.AtomicFiles;
import com.openmason.engine.format.omui.io.NativeAuthor;

import java.io.IOException;
import java.nio.file.Path;

/**
 * Deterministic, validated, atomic {@code .sbui} writing. An export that writes always reads:
 * the finished entries go through {@link SbuiReader}'s own decoding under the default limits
 * (including the shared budget for the embedded OMUI and component documents) before they
 * are returned.
 */
public final class SbuiWriter {

    private SbuiWriter() {
    }

    public static byte[] write(SbuiArchive a) throws UiFormatException {
        return NativeAuthor.call(byte[].class, "sbui_write", a);
    }

    public static void save(SbuiArchive a, Path target) throws IOException {
        AtomicFiles.write(target, write(a));
    }
}
