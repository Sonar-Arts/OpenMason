package com.openmason.engine.ui.assets.edit;

import com.openmason.engine.format.omui.OmuiArchive;
import com.openmason.engine.format.omui.UiFormatException;
import com.openmason.engine.ui.assets.NativeSources;
import com.openmason.engine.ui.assets.ProjectAssetSource;

/**
 * Relink a shared dependency to another project file, or rename a dependency id across the
 * whole document. Both are how an unresolved reference is repaired: editor saves keep the
 * unresolved row untouched until one of these runs. Native.
 */
public final class RelinkOperations {

    private RelinkOperations() {
    }

    /** Points shared {@code id} at {@code projectPath} and records that file's hash. */
    public static AssetEdit relink(OmuiArchive doc, String id, String projectPath, ProjectAssetSource project)
            throws UiFormatException {
        return EditAnswer.run(null, "asset_relink", doc, id, projectPath, NativeSources.project(project));
    }

    /**
     * Renames dependency {@code oldId} to {@code newId} in the table and every reference.
     * Lua source is never rewritten; scripts that mention the old id are reported so the
     * author can update them.
     */
    public static AssetEdit rename(OmuiArchive doc, String oldId, String newId) throws UiFormatException {
        return EditAnswer.run(null, "asset_rename", doc, oldId, newId);
    }
}
