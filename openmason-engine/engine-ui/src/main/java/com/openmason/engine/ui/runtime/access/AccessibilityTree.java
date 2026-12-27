package com.openmason.engine.ui.runtime.access;

import com.openmason.engine.format.omui.UiValue;
import com.openmason.engine.ui.runtime.UiDocumentInstance;
import com.openmason.engine.ui.runtime.UiElement;
import com.openmason.engine.ui.runtime.Wire;
import com.openmason.engine.ui.runtime.input.InputDevice;

import java.util.LinkedHashSet;

/** The semantic tree of a document, for a platform bridge, tests and the editor (docs/ui-program/ui-input.md). */
public final class AccessibilityTree {

    private AccessibilityTree() {
    }

    /** {@code device} decides which bindings the hints name. */
    public static AccessibleNode snapshot(UiDocumentInstance ui, InputDevice device) {
        return read(ui.call("accessibility", Wire.word(device, '_')));
    }

    private static AccessibleNode read(UiValue n) {
        return new AccessibleNode(text(n, "key"), text(n, "role"), text(n, "name"), text(n, "description"),
            text(n, "value"), new LinkedHashSet<>(Wire.list(Wire.get(n, "states"), Wire::text)),
            Wire.rect(Wire.get(n, "bounds")), Wire.list(Wire.get(n, "hints"), Wire::text),
            Wire.list(Wire.get(n, "children"), AccessibilityTree::read));
    }

    private static String text(UiValue n, String field) {
        return Wire.text(Wire.get(n, field));
    }

    public static String role(UiElement el) {
        return Wire.text(el.owner().call("accessible_role", el.handle()));
    }

    /** What a screen reader says for it. */
    public static String name(UiElement el) {
        return Wire.text(el.owner().call("accessible_name", el.handle()));
    }
}
