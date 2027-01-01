package com.openmason.engine.ui.theme;

import java.util.Map;

/**
 * A game's UI look (#384): its namespaced surfaces, symbols and widgets, and the bare legacy
 * names its documents used for them. Found with {@link java.util.ServiceLoader} (the game module
 * {@code provides} it). The engine's own surfaces and symbols are native.
 */
public interface UiThemeProvider {

    /** Adds this game's entries; every name it registers must be namespaced. */
    void contribute(UiTheme.Builder theme);

    /** Legacy bare widget types of documents and the namespaced ones they stand for. */
    default Map<String, String> widgetAliases() {
        return Map.of();
    }
}
