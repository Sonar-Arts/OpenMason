package com.openmason.engine.ui.assets.edit;

import com.openmason.engine.format.omui.OmuiArchive;
import com.openmason.engine.format.omui.UiFormatException;
import com.openmason.engine.ui.assets.AssetSource;
import com.openmason.engine.ui.assets.NativeSources;

import java.util.List;

/**
 * Embed and refresh-embedded-copy. Both snapshot a dependency <em>and its required
 * closure</em> ({@code requires}, transitively), so an embedded component never points at a
 * shared texture the project might not have. Native.
 */
public final class EmbedOperations {

    private EmbedOperations() {
    }

    /**
     * Turns {@code id} and the shared members of its closure into snapshots inside the
     * document. A required member that cannot be found blocks the command; an optional one
     * stays shared with a warning. Snapshots keep their {@code sourceHint} so refresh and
     * extract know where the original lives.
     */
    public static AssetEdit embed(OmuiArchive doc, String id, List<? extends AssetSource> sources)
            throws UiFormatException {
        NativeSources host = NativeSources.of(sources);
        return EditAnswer.run(host, "asset_embed", doc, id, host.wire(), NativeSources.containers());
    }

    /**
     * Re-snapshots {@code id} and the embedded members of its closure from their shared
     * originals. Unchanged snapshots are left alone; a member without a reachable original
     * keeps its snapshot (warning). Explicit by design: nothing refreshes snapshots implicitly.
     */
    public static AssetEdit refresh(OmuiArchive doc, String id, List<? extends AssetSource> sources)
            throws UiFormatException {
        NativeSources host = NativeSources.of(sources);
        return EditAnswer.run(host, "asset_refresh", doc, id, host.wire());
    }
}
