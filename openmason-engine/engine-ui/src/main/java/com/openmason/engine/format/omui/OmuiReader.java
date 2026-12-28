package com.openmason.engine.format.omui;

import com.openmason.engine.format.omui.UiDiagnostic.Code;
import com.openmason.engine.format.omui.io.NativeAuthor;

import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.List;
import java.util.Map;

/**
 * Reads {@code .omui} archives headlessly (no GL, no tool, no game classes), strictly: any
 * error fails the whole read with every diagnostic attached, so a caller never receives a
 * silently partial document. Unknown fields and entries are preserved, not dropped. Scripts
 * are carried as source text and never executed.
 *
 * <p>Version negotiation: same major and any minor reads (a newer minor adds a warning);
 * an older major fails with {@link Code#NEEDS_UPGRADE} — upgrading is an explicit
 * {@link OmuiUpgrader} step; a newer major fails with {@link Code#UNSUPPORTED_SCHEMA_VERSION}.
 */
public final class OmuiReader {

    /** A readable document plus everything worth telling the author about it. */
    public record Result(OmuiArchive archive, List<UiDiagnostic> diagnostics) {
    }

    private OmuiReader() {
    }

    public static Result read(Path path) throws IOException {
        long size = Files.size(path);
        if (size > ArchiveLimits.DEFAULT.maxTotalBytes()) {
            UiDiagnostics d = new UiDiagnostics();
            d.error(Code.LIMIT_EXCEEDED, "", "", "Archive is " + size + " bytes");
            throw new UiFormatException("Cannot read " + path, d.list());
        }
        return read(Files.readAllBytes(path));
    }

    public static Result read(byte[] archive) throws UiFormatException {
        return read(archive, ArchiveLimits.DEFAULT);
    }

    public static Result read(byte[] archive, ArchiveLimits limits) throws UiFormatException {
        return NativeAuthor.call(Result.class, "omui_read", archive, limits.wire());
    }

    /** Reads already-extracted entries (used by pack and by tests that edit single entries). */
    public static Result fromEntries(Map<String, byte[]> entries, ArchiveLimits limits) throws UiFormatException {
        return NativeAuthor.call(Result.class, "omui_read_entries", entries, limits.wire());
    }
}
