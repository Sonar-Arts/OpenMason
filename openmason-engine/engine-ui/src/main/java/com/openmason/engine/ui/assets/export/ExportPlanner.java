package com.openmason.engine.ui.assets.export;

import com.openmason.engine.format.omui.OmuiArchive;
import com.openmason.engine.format.omui.UiBytes;
import com.openmason.engine.format.omui.UiDiagnostic;
import com.openmason.engine.format.omui.UiManifest.HostRequirement;
import com.openmason.engine.ui.assets.AssetSource;
import com.openmason.engine.ui.assets.NativeSources;

import java.util.HashMap;
import java.util.List;
import java.util.Map;

/**
 * Plans an SBUI export from an editor document: resolves every dependency (and the components
 * it carries) through the project's sources, checks the closure, and decides per row whether
 * it travels in the source, is collected, or must ship as a shared resource.
 *
 * <p>Blocking (errors): an invalid document (which includes {@code requires} cycles and
 * unlisted references), a required dependency nothing provides, a component needing a shared
 * dependency the table lacks, recursive composition, a collected-entry name collision, a
 * font or sound that would be redistributed without licence provenance, and a sprite reference
 * to a missing or invalid region ({@link SpriteChecks}, #294).
 */
public final class ExportPlanner {

    /**
     * @param packs shared dependency id → resource pack it ships in (shared exports)
     */
    public record Request(ExportMode mode, Map<String, String> packs) {
        public Request {
            packs = packs == null ? Map.of() : Map.copyOf(packs);
        }

        public static Request of(ExportMode mode) {
            return new Request(mode, Map.of());
        }
    }

    private ExportPlanner() {
    }

    /** A plan as native code answers it: the caller has the bytes of what is collected. */
    record Answer(String documentId, List<PlanItem> items, List<HostRequirement> hostApis,
                  List<HostRequirement> providers, List<String> collected, Map<String, String> packs,
                  List<UiDiagnostic> diagnostics, UiBytes report) {

        ExportPlan plan(ExportMode mode, NativeSources host) {
            Map<String, UiBytes> bytes = new HashMap<>();
            for (PlanItem i : items) {
                if (collected.contains(i.id())) {
                    bytes.put(i.id(), host.bytes(i.sha256()));
                }
            }
            return new ExportPlan(documentId, mode, items, hostApis, providers, bytes, packs, diagnostics, report);
        }
    }

    public static ExportPlan plan(OmuiArchive doc, List<? extends AssetSource> sources, Request request) {
        NativeSources host = NativeSources.of(sources);
        return host.<Answer>ask(Answer.class, "export_plan", doc, host.wire(), request).plan(request.mode(), host);
    }
}
