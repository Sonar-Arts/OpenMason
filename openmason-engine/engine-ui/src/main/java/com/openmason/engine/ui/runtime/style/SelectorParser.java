package com.openmason.engine.ui.runtime.style;

import com.openmason.engine.format.omui.io.NativeAuthor;
import com.openmason.engine.format.omui.io.WireTypes;

import java.util.List;
import java.util.Set;

/** Selector lists as the runtime reads them; {@link com.openmason.engine.format.omui.UiSelectors} has their grammar. */
public final class SelectorParser {

    private SelectorParser() {
    }

    /**
     * @param customStates the sheet's declared custom states
     * @throws IllegalArgumentException with the grammar problem when the list is invalid
     */
    public static List<Selector> parseList(String list, Set<String> customStates) {
        return NativeAuthor.ask(WireTypes.list(Selector.class), "selectors", list, customStates);
    }
}
