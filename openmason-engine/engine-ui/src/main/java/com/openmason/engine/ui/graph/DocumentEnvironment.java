package com.openmason.engine.ui.graph;

import com.openmason.engine.format.omui.OmuiArchive;
import com.openmason.engine.format.omui.UiDependency;
import com.openmason.engine.format.omui.UiNode;
import com.openmason.engine.ui.runtime.UiDocumentSource;

import java.util.HashMap;
import java.util.Map;

/** Gathers the {@link GraphEnvironment} of a document. */
public final class DocumentEnvironment {

    private DocumentEnvironment() {
    }

    /**
     * @param source components and shared scripts; {@link UiDocumentSource#EMPTY} sees only
     *               the archive itself (instances then have no contract)
     */
    public static GraphEnvironment of(OmuiArchive doc, UiDocumentSource source) {
        UiDocumentSource src = source == null ? UiDocumentSource.EMPTY : source;
        Map<String, OmuiArchive> components = new HashMap<>();
        components(doc, src, components);
        Map<String, String> scripts = new HashMap<>();
        script(doc.document().codeBehind(), src, scripts);
        for (UiDependency d : doc.dependencies().entries()) {
            if (d.kind() == UiDependency.Kind.SCRIPT) {
                script(d.id(), src, scripts);
            }
        }
        return new GraphEnvironment(new OmuiArchive(doc.manifest(), doc.document(), null, null, doc.animations(),
            doc.stateMachines(), doc.scripts(), doc.dependencies(), null, null, null), components, scripts);
    }

    private static void components(OmuiArchive doc, UiDocumentSource source, Map<String, OmuiArchive> into) {
        for (UiNode n : doc.document().root().flatten()) {
            OmuiArchive c = n.instance() == null || into.containsKey(n.instance().component()) ? null
                : source.component(n.instance().component());
            if (c != null) {
                into.put(n.instance().component(), OmuiArchive.of(c.manifest(), c.document()));
                components(c, source, into);
            }
        }
    }

    private static void script(String id, UiDocumentSource source, Map<String, String> into) {
        String lua = id == null || id.indexOf(':') < 0 ? null : source.script(id);
        if (lua != null) {
            into.put(id, lua);
        }
    }
}
