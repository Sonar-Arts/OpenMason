package com.openmason.engine.ui.assets.export;

import com.openmason.engine.format.omui.OmuiArchive;
import com.openmason.engine.format.omui.UiDiagnostic;
import com.openmason.engine.format.omui.UiFormatException;
import com.openmason.engine.format.omui.io.AtomicFiles;
import com.openmason.engine.format.sbui.SbuiArchive;
import com.openmason.engine.format.sbui.SbuiExporter;
import com.openmason.engine.format.sbui.SbuiFormat;
import com.openmason.engine.format.sbui.SbuiWriter;
import com.openmason.engine.ui.assets.AssetSource;
import com.openmason.engine.ui.assets.NativeSources;

import java.io.IOException;
import java.nio.file.Path;
import java.util.List;

/** Plan, export and write an SBUI with its report: the one call an editor's Export command makes. */
public final class UiExportService {

    private static final String REPORT_SUFFIX = ".report.json";

    /** @param diagnostics plan findings followed by exporter findings */
    public record Result(SbuiArchive sbui, ExportPlan plan, List<UiDiagnostic> diagnostics) {
    }

    private UiExportService() {
    }

    /**
     * Plans and exports, compiling every behavior graph into its {@code derived/} Lua cache
     * (#291): an invalid graph blocks the export with its node-located problems.
     */
    public static Result export(OmuiArchive doc, List<? extends AssetSource> sources, ExportPlanner.Request request,
                                String assetId) throws UiFormatException {
        return export(doc, sources, request, assetId, null);
    }

    /**
     * @param assetId game-facing id, {@code null} for the document id
     * @param derived caches to ship, {@code null} to compile the document's graphs
     * @throws UiFormatException carrying the plan's findings when the plan is blocked, or the
     *                           exporter's when the export itself is refused
     */
    public static Result export(OmuiArchive doc, List<? extends AssetSource> sources, ExportPlanner.Request request,
                                String assetId, List<SbuiExporter.DerivedInput> derived) throws UiFormatException {
        NativeSources host = NativeSources.of(sources);
        Answer a = host.call(Answer.class, "export_document", doc, host.wire(), request, assetId, derived);
        return new Result(a.sbui(), a.plan().plan(request.mode(), host), a.diagnostics());
    }

    private record Answer(SbuiArchive sbui, ExportPlanner.Answer plan, List<UiDiagnostic> diagnostics) {
    }

    /**
     * Writes {@code target} ({@code .sbui}) and its report beside it, both atomically. The
     * report goes first, so a crash can leave a report without an export but never an export
     * without its report.
     */
    public static void save(Result result, Path target) throws IOException {
        AtomicFiles.write(reportPath(target), result.plan().report().toArray());
        SbuiWriter.save(result.sbui(), target);
    }

    /** {@code menu.sbui} → {@code menu.report.json}. */
    public static Path reportPath(Path target) {
        String name = target.getFileName().toString();
        String stem = name.endsWith(SbuiFormat.FILE_EXTENSION)
                ? name.substring(0, name.length() - SbuiFormat.FILE_EXTENSION.length())
                : name;
        return target.resolveSibling(stem + REPORT_SUFFIX);
    }
}
