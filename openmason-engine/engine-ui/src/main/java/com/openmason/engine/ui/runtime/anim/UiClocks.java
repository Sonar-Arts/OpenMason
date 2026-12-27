package com.openmason.engine.ui.runtime.anim;

import com.openmason.engine.format.omui.UiValue;
import com.openmason.engine.ui.runtime.UiDocumentInstance;
import com.openmason.engine.ui.runtime.Wire;

/**
 * The time sources of a document. {@link #UI} runs with its frames; the host advances {@link #GAME} while the game
 * runs, and sets clocks of its own ("battle"), which it may rewind. Unknown clocks throw.
 */
public record UiClocks(UiDocumentInstance ui) {

    public static final String UI = "ui";
    public static final String GAME = "game";

    public double now(String name) {
        return Wire.number(ui.call("clock", UiValue.of(name)));
    }

    /** At 0; does nothing to a clock that exists. */
    public void define(String name) {
        ui.call("clock_define", UiValue.of(name));
    }

    /** Ignores steps that are not positive and finite. */
    public void advance(String name, double seconds) {
        if (!Double.isFinite(seconds)) {
            return;
        }
        ui.call("clock_advance", UiValue.of(name), UiValue.of(seconds));
    }

    /** Defines it too; {@link #UI} cannot be set. */
    public void set(String name, double seconds) {
        if (!Double.isFinite(seconds)) {
            throw new IllegalArgumentException("clock time must be finite");
        }
        ui.call("clock_set", UiValue.of(name), UiValue.of(seconds));
    }
}
