package com.openmason.engine.ui.runtime.input;

import com.openmason.engine.format.omui.UiValue;
import com.openmason.engine.ui.runtime.UiElement;
import com.openmason.engine.ui.runtime.Wire;

/** The editor of one {@code TextField}. Indices count UTF-16 units. */
public record TextFieldController(UiElement element) {

    private UiValue get(String field) {
        return Wire.get(element.owner().call("text_field", element.handle()), field);
    }

    public String text() {
        return Wire.text(get("text"));
    }

    public int caret() {
        return Wire.whole(get("caret"));
    }

    public int selectionStart() {
        return Wire.whole(get("selectionStart"));
    }

    public int selectionEnd() {
        return Wire.whole(get("selectionEnd"));
    }

    public String selectedText() {
        return text().substring(selectionStart(), selectionEnd());
    }

    public void select(int anchor, int caret) {
        element.owner().call("select_text", element.handle(), UiValue.of(anchor), UiValue.of(caret));
    }

    public boolean focused() {
        return Wire.flag(get("focused"));
    }

    public boolean caretVisible() {
        return Wire.flag(get("caretVisible"));
    }

    /** What is drawn: the preedit included, a password masked. */
    public String displayText() {
        return Wire.text(get("shown"));
    }

    public int displayCaret() {
        return Wire.whole(get("shownCaret"));
    }
}
