package com.openmason.engine.ui.assets.edit;

import com.openmason.engine.format.omui.OmuiArchive;
import com.openmason.engine.format.omui.UiFormatException;
import com.openmason.engine.ui.assets.NativeSources;
import com.openmason.engine.ui.assets.ProjectAssetSource;

/** Extract-to-project: an embedded snapshot becomes a shared project asset. Native. */
public final class ExtractOperations {

    private ExtractOperations() {
    }

    /**
     * Writes the snapshot of {@code id} into the project (at its {@code sourceHint}, else the
     * convention path) and turns the row shared. When the project already holds the id with
     * different bytes, {@code policy} decides; identical bytes simply relink. The snapshot
     * entry is removed unless another row uses it.
     */
    public static AssetEdit extractToProject(OmuiArchive doc, String id, ProjectAssetSource project,
                                             CollisionPolicy policy) throws UiFormatException {
        return EditAnswer.run(null, "asset_extract", doc, id, NativeSources.project(project), policy);
    }
}
