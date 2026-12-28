package com.openmason.engine.ui.assets.edit;

import com.openmason.engine.format.omui.OmuiArchive;
import com.openmason.engine.format.omui.UiDiagnostic;
import com.openmason.engine.format.omui.UiFormatException;
import com.openmason.engine.format.omui.io.NativeAuthor;

import java.util.List;

/** What a native asset command answers. */
record EditAnswer(String label, OmuiArchive before, OmuiArchive after, List<ProjectWrite> writes,
                     List<UiDiagnostic> diagnostics) {

    /** Runs a command on {@code doc}, its first argument; {@code host} is asked for assets, or null. */
    static AssetEdit run(NativeAuthor.Host host, String operation, OmuiArchive doc, Object... args)
            throws UiFormatException {
        Object[] all = new Object[args.length + 1];
        all[0] = doc;
        System.arraycopy(args, 0, all, 1, args.length);
        return NativeAuthor.<EditAnswer>call(EditAnswer.class, host, operation, all).edit(doc);
    }

    AssetEdit edit(OmuiArchive of) {
        return new AssetEdit(label, of, after, writes, diagnostics);
    }
}
