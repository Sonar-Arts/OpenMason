package com.openmason.api.target;

import com.openmason.engine.format.omui.UiDependency;
import com.openmason.engine.ui.assets.AssetKinds;

import java.util.Objects;

/**
 * Where a {@link GameTarget} keeps its UI, relative to its resource tree (C14, #380). Since 2026-12-03 games
 * take the Unity/Unreal model: their UI ships as <b>source</b>. One content folder, laid out by convention
 * ({@code <namespace>/<path><ext>}), holds the game's screens as documents ({@code <ns>/<path>.omui}, which the
 * game opens and imports at load) and every shared asset they depend on (components, textures, sprite sheets,
 * fonts, sounds). The folder is meant to be the {@code UI/} folder of an Open Mason project kept in the game's
 * tree, so the editor edits the game's own files. "Deploy" copies a document and the project assets it needs
 * into this folder and skips files that are already identical: from that project it is only the host check.
 * SBUI exports remain bundles, for resource packs and mods.
 *
 * @param content the content folder ({@code ui/content/UI})
 */
public record UiDeployLayout(String content) {

    public UiDeployLayout {
        content = trimSlashes(Objects.requireNonNull(content, "content"));
    }

    /** Where screen {@code documentId} ({@code <ns>:<path>}) lives in the game: its source document. */
    public String screenPath(String documentId) {
        return join(content, AssetKinds.fileName(documentId, UiDependency.Kind.COMPONENT, null));
    }

    /** Where a shared asset file ({@code <ns>/<path><ext>}) lives in the game. */
    public String sharedPath(String fileName) {
        return join(content, fileName);
    }

    private static String join(String folder, String rel) {
        return folder.isEmpty() ? rel : folder + "/" + rel;
    }

    private static String trimSlashes(String s) {
        String out = s.replace('\\', '/');
        while (out.startsWith("/")) {
            out = out.substring(1);
        }
        while (out.endsWith("/")) {
            out = out.substring(0, out.length() - 1);
        }
        return out;
    }
}
