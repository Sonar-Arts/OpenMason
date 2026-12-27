package com.openmason.engine.ui.script;

import com.openmason.engine.ui.data.UiHost;
import com.openmason.engine.ui.runtime.binding.UiBinder;
import com.openmason.engine.ui.runtime.binding.UiConverters;
import com.openmason.engine.ui.runtime.paint.UiDocumentView;

/** Opens the code-behind of a view, in the order the parts need each other: load, bind, open. */
public final class UiScripts {

    private UiScripts() {
    }

    /**
     * Problems in a script are diagnostics; the screen still opens.
     *
     * @param host     null for a document without host data
     * @param fallback converters the scripts do not declare; may be null
     */
    public static UiScriptRuntime open(UiDocumentView view, UiHost host, UiConverters fallback, UiScriptOptions options,
                                       UiScriptServices services) {
        UiScriptRuntime rt = UiScriptRuntime.load(view.instance(), options, services);
        if (host != null && view.binder() == null) {
            view.bind(UiBinder.open(view.instance(), host, fallback));
        }
        view.extend(rt);
        rt.open();
        return rt;
    }

    /** Null when the view has none. */
    public static UiScriptRuntime of(UiDocumentView view) {
        for (UiDocumentView.Extension e : view.extensions()) {
            if (e instanceof UiScriptRuntime rt) {
                return rt;
            }
        }
        return null;
    }
}
