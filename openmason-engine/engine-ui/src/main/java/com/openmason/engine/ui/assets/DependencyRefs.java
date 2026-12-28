package com.openmason.engine.ui.assets;

import com.openmason.engine.format.omui.OmuiArchive;
import com.openmason.engine.format.omui.io.NativeAuthor;
import com.openmason.engine.format.omui.io.WireTypes;

import java.util.Collection;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Set;

/**
 * Which dependencies a document refers to: in its structure, its values ({@code <sheet>#<sprite>} counts for the
 * sheet) and the rows of its table (docs/ui-program/ui-asset-resolution.md section 4). Native.
 */
public final class DependencyRefs {

    private DependencyRefs() {
    }

    /** Ids from the document's table that the document references, in code-point order. */
    public static Set<String> referenced(OmuiArchive doc) {
        return new LinkedHashSet<>(NativeAuthor.<List<String>>ask(WireTypes.TEXTS, "asset_references", doc));
    }

    /**
     * Rows reachable from {@code roots} through {@code requires} and {@code fallback} edges:
     * everything a runtime may load for them.
     */
    public static Set<String> reachable(OmuiArchive doc, Collection<String> roots) {
        return new LinkedHashSet<>(NativeAuthor.<List<String>>ask(WireTypes.TEXTS, "asset_reachable", doc, roots));
    }
}
