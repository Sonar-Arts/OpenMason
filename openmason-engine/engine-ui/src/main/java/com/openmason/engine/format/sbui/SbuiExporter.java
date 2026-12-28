package com.openmason.engine.format.sbui;

import com.openmason.engine.format.omui.io.NativeAuthor;
import com.openmason.engine.format.omui.ArchiveLimits;
import com.openmason.engine.format.omui.OmuiArchive;
import com.openmason.engine.format.omui.OmuiFormat;
import com.openmason.engine.format.omui.OmuiWriter;
import com.openmason.engine.format.omui.UiBytes;
import com.openmason.engine.format.omui.UiDependency;
import com.openmason.engine.format.omui.UiDiagnostic;
import com.openmason.engine.format.omui.UiDiagnostic.Code;
import com.openmason.engine.format.omui.UiDiagnostics;
import com.openmason.engine.format.omui.UiFormatException;
import com.openmason.engine.format.omui.UiRequirements;
import com.openmason.engine.format.omui.UiValue;
import com.openmason.engine.format.sbui.SbuiManifest.DerivedEntry;
import com.openmason.engine.format.sbui.SbuiManifest.DerivedKind;
import com.openmason.engine.format.sbui.SbuiManifest.Location;
import com.openmason.engine.format.sbui.SbuiManifest.SbuiDependency;
import com.openmason.engine.format.sbui.SbuiManifest.SourceRef;

import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

/**
 * Builds an {@link SbuiArchive} from an authoritative {@link OmuiArchive}. The exporter does
 * not resolve project assets or compile graphs: the caller (#285 export planner, #291
 * compiler) hands it collected bytes and derived outputs, and it records hashes, resolution
 * rows and requirement unions, refusing anything inconsistent.
 */
public final class SbuiExporter {

    /**
     * Inputs of one export.
     *
     * @param assetId    game-facing id; {@code null} uses the document id
     * @param collected  shared dependency id → bytes to embed in the SBUI (collect-all /
     *                   selective embedding). Entries are named {@code assets/<id path><ext>}
     * @param collectAll when true every required shared dependency must be collected
     * @param packs      shared dependency id → resource pack id it ships in (optional)
     * @param derived    derived caches to ship
     */
    public record Options(String assetId, Map<String, UiBytes> collected, boolean collectAll,
                          Map<String, String> packs, List<DerivedInput> derived) {
        public Options {
            collected = collected == null ? Map.of() : Map.copyOf(collected);
            packs = packs == null ? Map.of() : Map.copyOf(packs);
            derived = derived == null ? List.of() : List.copyOf(derived);
        }

        public static Options shared() {
            return new Options(null, Map.of(), false, Map.of(), List.of());
        }
    }

    /**
     * A derived cache produced by a compiler/baker.
     *
     * @param name   file name under {@code derived/} ({@code graphs/behaviors.lua})
     * @param source {@code graph:<id>} or {@code dependency:<id>}
     */
    public record DerivedInput(String name, DerivedKind kind, String source, UiBytes bytes, String compiler,
                               String compilerVersion) {
    }

    public record Export(SbuiArchive archive, List<UiDiagnostic> diagnostics) {
    }

    private SbuiExporter() {
    }

    public static Export export(OmuiArchive source, Options options) throws UiFormatException {
        return NativeAuthor.call(Export.class, "sbui_export", source, options);
    }
}
