package com.openmason.main.systems.uiEditor.view;

import com.openmason.engine.ui.paint.Typeface;
import com.openmason.main.systems.target.TargetUi;
import com.openmason.main.systems.uiEditor.document.UiEditorDocument;
import com.openmason.main.systems.uiEditor.service.UiDocumentService;
import com.openmason.main.systems.uiEditor.service.UiProjectContext;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.nio.file.Path;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;

/**
 * The open UI documents with the runtime and view state of each, for the {@code ui_*} tools and {@code om.ui}. The editor
 * itself is the C++ one (OpenMason #210).
 */
public final class UiEditorContext implements AutoCloseable {

    private static final Logger logger = LoggerFactory.getLogger(UiEditorContext.class);

    public final UiDocumentService service;
    public final UiProjectContext project;
    private final Map<UiEditorDocument, DesignerRuntime> runtimes = new HashMap<>();
    private final Map<UiEditorDocument, DocumentViewState> views = new HashMap<>();
    private Typeface typeface;
    private boolean typefaceFailed;

    public UiEditorContext(UiDocumentService service) {
        this.service = service;
        this.project = service.project();
    }

    public UiEditorDocument doc() {
        return service.active();
    }

    /** {@code d}'s runtime (created on demand), or null without a font. */
    public DesignerRuntime runtime(UiEditorDocument d) {
        Typeface tf = typeface();
        if (tf == null) {
            return null;
        }
        return runtimes.computeIfAbsent(d, k -> {
            DesignerRuntime r = new DesignerRuntime(k, project, tf);
            r.setOnFilesChanged(this::assetFilesChanged);
            return r;
        });
    }

    public DocumentViewState view(UiEditorDocument d) {
        return views.computeIfAbsent(d, WorkspaceStamp::restore);
    }

    /** Once per frame: lets go of what belonged to closed documents. */
    public void beginFrame() {
        for (UiEditorDocument d : runtimes.keySet().toArray(UiEditorDocument[]::new)) {
            if (!service.documents().contains(d)) {
                runtimes.remove(d).close();
            }
        }
        views.keySet().removeIf(d -> !service.documents().contains(d));
    }

    /**
     * Project files changed under the documents (a texture saved, a sprite sheet written): every open document re-reads its
     * resolved assets, so every shared reference updates.
     */
    public void assetFilesChanged(List<Path> files) {
        Set<String> stale = new HashSet<>();
        for (DesignerRuntime r : runtimes.values()) {
            stale.addAll(r.assetsChanged());
        }
        // release superseded texture revisions no open document still draws (closed after the
        // texture cache's grace period, so a frame already holding one finishes with it)
        com.openmason.engine.ui.runtime.paint.ResolvedUiAssets any = null;
        for (DesignerRuntime r : runtimes.values()) {
            stale.removeAll(r.textureKeysInUse());
            if (any == null) {
                any = r.resolvedAssets();
            }
        }
        if (any != null && !stale.isEmpty()) {
            any.forget(stale);
        }
        logger.debug("UI assets changed: {} (evicted {} texture revisions)", files, stale.size());
    }

    public Typeface typeface() {
        if (typeface == null && !typefaceFailed) {
            try {
                typeface = TargetUi.loadTypeface();
            } catch (Exception e) {
                typefaceFailed = true;
                logger.error("UI editor: cannot load the UI font", e);
            }
        }
        return typeface;
    }

    @Override
    public void close() {
        runtimes.values().forEach(DesignerRuntime::close);
        runtimes.clear();
        if (typeface != null) {
            typeface.close();
            typeface = null;
        }
    }
}
