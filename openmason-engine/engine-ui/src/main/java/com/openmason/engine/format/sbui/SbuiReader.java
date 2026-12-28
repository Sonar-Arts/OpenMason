package com.openmason.engine.format.sbui;

import com.openmason.engine.format.omui.io.NativeAuthor;
import com.openmason.engine.format.omui.ArchiveLimits;
import com.openmason.engine.format.omui.OmuiArchive;
import com.openmason.engine.format.omui.OmuiReader;
import com.openmason.engine.format.omui.SchemaVersion;
import com.openmason.engine.format.omui.UiBytes;
import com.openmason.engine.format.omui.UiDiagnostic;
import com.openmason.engine.format.omui.UiDiagnostic.Code;
import com.openmason.engine.format.omui.UiDiagnostics;
import com.openmason.engine.format.omui.UiFormatException;
import com.openmason.engine.format.omui.UiValue;
import com.openmason.engine.format.sbui.SbuiManifest.DerivedEntry;
import com.openmason.engine.format.sbui.SbuiManifest.DerivedKind;

import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

/**
 * Reads {@code .sbui} exports headlessly and strictly: the embedded OMUI is decoded and
 * validated with the same rules as a stand-alone document, its digest and every dependency
 * resolution row are checked, and derived caches are compared with their current sources.
 */
public final class SbuiReader {

    /** What to do with a derived cache whose source or compiler changed. */
    public enum StalePolicy {
        /** Fail the read (game runtime default: never run an outdated cache). */
        REJECT,
        /** Warn and list it in {@link Result#staleDerived()} so the caller rebuilds it (editor import). */
        REPORT
    }

    /**
     * @param stalePolicy      handling of stale derived caches
     * @param compilerVersions derived kind → the host's current compiler version; a cache built
     *                         by a different version is stale. Absent kinds are not checked
     */
    public record Options(StalePolicy stalePolicy, Map<DerivedKind, String> compilerVersions, ArchiveLimits limits) {
        public static final Options RUNTIME = new Options(StalePolicy.REJECT, Map.of(), ArchiveLimits.DEFAULT);
        public static final Options EDITOR = new Options(StalePolicy.REPORT, Map.of(), ArchiveLimits.DEFAULT);

        public Options {
            compilerVersions = Map.copyOf(compilerVersions);
        }

        Map<String, Object> wire() {
            return Map.of("rejectStale", stalePolicy == StalePolicy.REJECT, "compilerVersions", compilerVersions,
                "limits", limits.wire());
        }
    }

    public record Result(SbuiArchive archive, List<DerivedEntry> staleDerived, List<UiDiagnostic> diagnostics) {
    }

    private SbuiReader() {
    }

    public static Result read(Path path, Options options) throws IOException {
        if (Files.size(path) > options.limits().maxTotalBytes()) {
            UiDiagnostics d = new UiDiagnostics();
            d.error(Code.LIMIT_EXCEEDED, "", "", "Archive is too large");
            throw new UiFormatException("Cannot read " + path, d.list());
        }
        return read(Files.readAllBytes(path), options);
    }

    public static Result read(byte[] archive, Options options) throws UiFormatException {
        return NativeAuthor.call(Result.class, "sbui_read", archive, options.wire());
    }

    public static Result fromEntries(Map<String, byte[]> entries, Options options) throws UiFormatException {
        return NativeAuthor.call(Result.class, "sbui_read_entries", entries, options.wire());
    }
}
