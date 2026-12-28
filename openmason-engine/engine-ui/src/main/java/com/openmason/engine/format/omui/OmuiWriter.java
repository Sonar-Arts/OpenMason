package com.openmason.engine.format.omui;

import com.openmason.engine.format.omui.io.AtomicFiles;
import com.openmason.engine.format.omui.io.NativeAuthor;
import com.openmason.engine.format.omui.io.WireTypes;

import java.io.IOException;
import java.nio.file.Path;
import java.util.Map;

/**
 * Writes {@code .omui} archives deterministically: canonical JSON for every owned entry,
 * verbatim bytes for assets, scripts, editor and unknown entries, fixed ZIP metadata. The
 * same {@link OmuiArchive} always yields the same bytes. Invalid documents are refused.
 *
 * <p>Two guarantees beyond validation: the bytes declare every optional feature the document
 * uses ({@link UiFeatures#withInferred}), and a document that saves always reopens — the
 * reader's bounds ({@link ArchiveLimits#DEFAULT}: entry count and sizes, JSON nesting, tree
 * size and depth, graph size) are applied to the canonical entries before they are returned.
 */
public final class OmuiWriter {

    private OmuiWriter() {
    }

    /** Canonical entries of {@code a}, in the order they are written. */
    public static Map<String, UiBytes> entries(OmuiArchive a) throws UiFormatException {
        return entries(a, ArchiveLimits.DEFAULT);
    }

    /** Canonical entries of {@code a}, refused when a reader with {@code limits} could not reopen them. */
    public static Map<String, UiBytes> entries(OmuiArchive a, ArchiveLimits limits) throws UiFormatException {
        return NativeAuthor.call(WireTypes.UI_BYTES_BY_NAME, "omui_entries", a, limits.wire());
    }

    public static byte[] write(OmuiArchive a) throws UiFormatException {
        return NativeAuthor.call(byte[].class, "omui_write", a);
    }

    /** Writes the archive atomically: the target is the old file or the complete new one, never a mix. */
    public static void save(OmuiArchive a, Path target) throws IOException {
        AtomicFiles.write(target, write(a));
    }
}
