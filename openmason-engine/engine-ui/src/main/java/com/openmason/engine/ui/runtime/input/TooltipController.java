package com.openmason.engine.ui.runtime.input;

import com.openmason.engine.format.omui.UiValue;
import com.openmason.engine.ui.runtime.UiDocumentInstance;
import com.openmason.engine.ui.runtime.UiElement;
import com.openmason.engine.ui.runtime.UiRect;
import com.openmason.engine.ui.runtime.Wire;

/** The hovered element's tooltip after a delay, the focused element's at once. */
public record TooltipController(UiDocumentInstance ui) {

    /** {@code x, y}: the pointer, or below the focused element. */
    public record Tooltip(UiElement target, String text, UiRect anchor, float x, float y, boolean fromFocus) {
    }

    /** Null while none shows. */
    public Tooltip current() {
        UiValue t = ui.call("tooltip");
        return t instanceof UiValue.Null ? null : new Tooltip(ui.element(Wire.get(t, "target")),
            Wire.text(Wire.get(t, "text")), Wire.rect(Wire.get(t, "anchor")), Wire.real(Wire.get(t, "x")),
            Wire.real(Wire.get(t, "y")), Wire.flag(Wire.get(t, "fromFocus")));
    }
}
