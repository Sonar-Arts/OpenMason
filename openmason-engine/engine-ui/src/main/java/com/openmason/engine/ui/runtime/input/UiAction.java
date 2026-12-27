package com.openmason.engine.ui.runtime.input;

/**
 * Device-independent UI actions (#288). Keys and controller buttons map to these through the
 * player's {@link UiActionMap}; {@code actionHints} in documents name them by {@link #id()}
 * ({@code "ui.submit"}), so a hint shows whatever the player bound.
 */
public enum UiAction {
    NAVIGATE_UP("ui.navigate.up"),
    NAVIGATE_DOWN("ui.navigate.down"),
    NAVIGATE_LEFT("ui.navigate.left"),
    NAVIGATE_RIGHT("ui.navigate.right"),
    /** Next in tab order (Tab, right bumper). */
    NEXT("ui.next"),
    /** Previous in tab order (Shift+Tab, left bumper). */
    PREVIOUS("ui.previous"),
    /** Activate the focused element (Enter, Space, controller A). Never auto-repeats. */
    SUBMIT("ui.submit"),
    /** Back out: dismiss a popup, cancel a drag, revert a text edit, close a dialog. Never auto-repeats. */
    CANCEL("ui.cancel"),
    PAGE_UP("ui.page.up"),
    PAGE_DOWN("ui.page.down");

    private final String id;

    UiAction(String id) {
        this.id = id;
    }

    public String id() {
        return id;
    }

    public static UiAction fromId(String id) {
        for (UiAction a : values()) {
            if (a.id.equals(id)) {
                return a;
            }
        }
        return null;
    }
}
