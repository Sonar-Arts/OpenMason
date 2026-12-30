package com.openmason.engine.ui.runtime.input;

import com.openmason.engine.ui.data.UiValue;
import com.openmason.engine.ui.runtime.UiDocumentInstance;
import com.openmason.engine.ui.runtime.UiElement;
import com.openmason.engine.ui.runtime.Wire;

/** What has the focus, and the modal that confines it. */
public final class FocusManager {

    private final UiDocumentInstance ui;

    FocusManager(UiDocumentInstance ui) {
        this.ui = ui;
    }

    public UiElement focused() {
        return ui.element(state(0));
    }

    /** The topmost open modal, or null. */
    public UiElement activeModal() {
        return ui.element(state(2));
    }

    private UiValue state(int i) {
        return Wire.item(ui.call("focus_state"), i);
    }

    /** Focuses {@code el} from code. False when it cannot take the focus now. */
    public boolean focus(UiElement el) {
        return Wire.flag(ui.call("focus", el.handle(), UiValue.of("program")));
    }
}
