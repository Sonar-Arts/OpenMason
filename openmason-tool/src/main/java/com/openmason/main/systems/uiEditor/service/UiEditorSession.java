package com.openmason.main.systems.uiEditor.service;

import com.openmason.engine.format.omui.UiBytes;
import com.openmason.main.systems.uiEditor.document.UiEditorDocument;
import com.openmason.main.systems.uiEditor.timeline.TimelineViewState;
import com.openmason.main.systems.uiEditor.view.UiEditorContext;
import com.openmason.main.systems.uiEditor.view.WorkspaceStamp;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.List;
import java.util.Map;
import java.util.function.Supplier;

/**
 * The open UI documents of this editor, without a window: the UI workspace is the C++ editor's (OpenMason #210). The
 * {@code ui_*} tools and {@code om.ui} work on these until they move there, too (#9).
 */
public final class UiEditorSession implements AutoCloseable {

    private static final Logger logger = LoggerFactory.getLogger(UiEditorSession.class);

    private final UiEditorContext ctx;
    private final UiDocumentService service;
    private final TextureEditBridge textures = new TextureEditBridge();
    /** The canvas settings of the project, which only the C++ editor uses; they come back as they were. */
    private Map<String, String> settings = Map.of();

    public UiEditorSession(Supplier<Path> projectRoot) {
        this.service = new UiDocumentService(new UiProjectContext(projectRoot), new UiRecoveryService());
        this.ctx = new UiEditorContext(service);
        service.setWorkspaceStamp(d -> WorkspaceStamp.stamp(d, ctx.view(d)));
        service.setEditorStamps(d -> {
            UiBytes timeline = ctx.view(d).timeline.stamp(d.archive());
            return timeline == null ? Map.of() : Map.of(TimelineViewState.ENTRY, timeline);
        });
    }

    public UiEditorContext context() {
        return ctx;
    }

    public UiDocumentService service() {
        return service;
    }

    /** Once per frame: crash recovery, and what closed documents held. */
    public void tick(float dt) {
        service.tick(dt);
        ctx.beginFrame();
    }

    /** A texture was saved: re-wraps the container it is the source of (if any) and refreshes every open document. */
    public void textureSaved(Path file) {
        List<Path> changed;
        try {
            changed = textures.saved(file);
        } catch (IOException e) {
            changed = List.of(file);
            logger.warn("Texture saved, but its texture container could not be re-exported: {}", e.getMessage());
        }
        ctx.assetFilesChanged(changed);
    }

    // ── project session ─────────────────────────────────────────────────────

    public Map<String, String> settings() {
        return settings;
    }

    /** Saved documents' paths (project-relative when inside it), for the .omp. */
    public List<String> documents() {
        return service.documents().stream().filter(d -> d.file() != null).map(this::stored).toList();
    }

    public String active() {
        UiEditorDocument d = ctx.doc();
        return d == null || d.file() == null ? null : stored(d);
    }

    private String stored(UiEditorDocument d) {
        String rel = ctx.project.relative(d.file());
        return rel != null ? rel : d.file().toAbsolutePath().toString();
    }

    /** Re-opens recorded documents; missing files are skipped with a warning (nothing else changes). */
    public void restore(List<String> documents, String active, Map<String, String> recordedSettings) {
        settings = recordedSettings == null ? Map.of() : Map.copyOf(recordedSettings);
        Path root = ctx.project.root();
        UiEditorDocument activeDoc = null;
        for (String p : documents) {
            Path file = root != null && !Path.of(p).isAbsolute() ? root.resolve(p) : Path.of(p);
            if (!Files.isRegularFile(file)) {
                logger.warn("Project lists a UI document that no longer exists: {}", p);
                continue;
            }
            UiDocumentService.OpenResult r = service.open(file);
            if (r.document() != null && p.equals(active)) {
                activeDoc = r.document();
            }
        }
        if (activeDoc != null) {
            service.activate(activeDoc);
        }
    }

    // ── saving with the project ─────────────────────────────────────────────

    /**
     * Saves every dirty document that already has a file or a convention path, and clean ones whose view changed.
     *
     * @return one line per document that was not saved (the caller shows them; empty = all saved)
     */
    public List<String> saveAllInPlace() {
        for (UiEditorDocument d : service.documents()) {
            if (!d.isDirty() && d.file() != null && d.origin() != UiEditorDocument.Origin.SBUI_COPY
                    && service.editorStampsChanged(d)) {
                String err = service.save(d);
                if (err != null) {
                    logger.warn("UI document {}: view state not saved: {}", d.title(), err);
                }
            }
        }
        List<String> failed = new ArrayList<>();
        for (UiEditorDocument d : service.dirtyDocuments()) {
            if (service.defaultTarget(d) == null) {
                failed.add(d.title() + ": no location (use Save As)");
                continue;
            }
            String err = service.save(d);
            if (err != null) {
                logger.warn("UI document {} not saved: {}", d.title(), err);
                d.setLastMessage(err);
                failed.add(d.title() + ": " + err);
            }
        }
        return failed;
    }

    /** Drops every document without asking (unsaved changes were dealt with). */
    public void discardAll() {
        service.closeAll();
        settings = Map.of();
    }

    /** Documents that are still dirty keep a fresh recovery slot; every other slot is cleared. */
    @Override
    public void close() {
        for (UiEditorDocument d : service.documents()) {
            if (d.isDirty()) {
                service.recovery().write(d);
            } else {
                service.recovery().clear(d);
            }
        }
        ctx.close();
    }
}
