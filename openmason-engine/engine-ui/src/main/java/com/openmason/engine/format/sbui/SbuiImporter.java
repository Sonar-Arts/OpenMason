package com.openmason.engine.format.sbui;

import com.openmason.engine.format.omui.io.NativeAuthor;
import com.openmason.engine.format.omui.OmuiArchive;
import com.openmason.engine.format.omui.OmuiFormat;
import com.openmason.engine.format.omui.UiBytes;
import com.openmason.engine.format.omui.OmuiValidator;
import com.openmason.engine.format.omui.UiDependency;
import com.openmason.engine.format.omui.UiDiagnostics;
import com.openmason.engine.format.omui.UiFormatException;
import com.openmason.engine.format.omui.UiValue;
import com.openmason.engine.format.sbui.SbuiManifest.Location;
import com.openmason.engine.format.sbui.SbuiManifest.SbuiDependency;

import java.util.ArrayList;
import java.util.HashSet;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.Set;

/**
 * Turns an SBUI back into an editable OMUI. The embedded canonical OMUI <em>is</em> the
 * editable copy — nothing is reconstructed from runtime data — plus a provenance record in
 * {@code editor/provenance.json} (editor-only, ignored by runtimes). Scripts stay source and
 * are never run. Derived caches are dropped: the editor regenerates them from their sources.
 */
public final class SbuiImporter {

    public static final String PROVENANCE_ENTRY = OmuiFormat.EDITOR_DIR + "provenance.json";

    /**
     * @param document  editable OMUI with provenance
     * @param collected dependencies the export carried in its own {@code assets/} (id → bytes),
     *                  for #285 to import into the project
     */
    public record Imported(OmuiArchive document, Map<String, UiBytes> collected) {
    }

    private SbuiImporter() {
    }

    /** Editable copy that keeps shared dependencies shared. */
    public static Imported importEditable(SbuiArchive sbui) {
        return NativeAuthor.ask(Imported.class, "sbui_import", sbui, false);
    }

    /**
     * Editable copy that turns every collected dependency into an embedded snapshot inside the
     * OMUI, so the document opens in a clean project with all of its assets.
     *
     * <p>A collected entry name can coincide with one of the source's own embedded assets
     * (ids may contain {@code .}: {@code x:ui/a.png} without a hint and {@code x:ui/a} with a
     * {@code .png} hint both collect to {@code assets/x/ui/a.png}); the collected copy then
     * moves to a free sibling name instead of overwriting the embedded bytes.
     *
     * @throws UiFormatException when the result would not be a valid OMUI document
     */
    public static Imported importPortable(SbuiArchive sbui) throws UiFormatException {
        return NativeAuthor.call(Imported.class, "sbui_import", sbui, true);
    }
}
