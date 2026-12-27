package com.openmason.engine.ui.runtime.input;

import com.openmason.engine.format.omui.UiValue;
import com.openmason.engine.ui.runtime.UiDocumentInstance;
import com.openmason.engine.ui.runtime.UiElement;
import com.openmason.engine.ui.runtime.Wire;

import java.util.HashMap;
import java.util.List;
import java.util.Map;
import java.util.function.Consumer;

/** What has the focus, and the modals and popups that confine it. */
public final class FocusManager {

    private final UiDocumentInstance ui;
    private final Map<Integer, Consumer<DismissReason>> dismissed = new HashMap<>();
    private int lastPopup;

    FocusManager(UiDocumentInstance ui) {
        this.ui = ui;
        ui.answer("dismissed", v -> {
            dismissed.remove(Wire.whole(Wire.item(v, 0)))
                .accept(Wire.constant(DismissReason.class, Wire.item(v, 1)));
            return null;
        });
    }

    public UiElement focused() {
        return ui.element(state(0));
    }

    /** Whether the focus shows ({@code :focus-visible}): it came from keys or a controller. */
    public boolean focusVisible() {
        return Wire.flag(state(1));
    }

    /** The topmost open modal, or null. */
    public UiElement activeModal() {
        return ui.element(state(2));
    }

    private UiValue state(int i) {
        return Wire.item(ui.call("focus_state"), i);
    }

    public List<UiElement> tabOrder() {
        return ui.elements(ui.call("tab_order"));
    }

    /** False when the element cannot take the focus now. */
    public boolean focus(UiElement el, InputDevice device) {
        return Wire.flag(ui.call("focus", el.handle(), Wire.word(device, '_')));
    }

    public void blur(InputDevice device) {
        ui.call("blur", Wire.word(device, '_'));
    }

    public void openModal(UiElement el) {
        ui.call("open_modal", el.handle());
    }

    /** {@code anchor}, or null: a press on it closes the popup and does not open it again. */
    public void openPopup(UiElement el, UiElement anchor, Consumer<DismissReason> onDismiss) {
        int id = 0;
        if (onDismiss != null) {
            id = ++lastPopup;
            dismissed.put(id, onDismiss);
        }
        ui.call("open_popup", el.handle(), anchor == null ? UiValue.NULL : anchor.handle(), UiValue.of(id));
    }

    public void close(UiElement el) {
        ui.call("close_scope", el.handle());
    }

    public boolean isOpen(UiElement el) {
        return Wire.flag(ui.call("scope_open", el.handle()));
    }
}
