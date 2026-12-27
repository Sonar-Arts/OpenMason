package com.openmason.engine.ui.runtime;

/** The text an element shows, localized. */
public final class UiTexts {

    private UiTexts() {
    }

    public static String label(UiElement el) {
        return Wire.text(el.owner().call("label_text", el.handle()));
    }
}
