package com.openmason.engine.ui.data;

import java.util.HashMap;
import java.util.Map;
import java.util.Objects;

/** The actions a host offers (#289), by id. */
public final class ActionRegistry {

    private final Map<String, ActionHandler> handlers = new HashMap<>();
    private final UiHost host;

    ActionRegistry(UiHost host) {
        this.host = host;
    }

    /** @throws IllegalArgumentException when the id is taken */
    public void register(ActionSpec spec, ActionHandler handler) {
        Objects.requireNonNull(handler, "handler");
        host.call("action", UiValue.of(spec.id()), UiValue.of(spec.contract().version()), spec.wire());
        handlers.put(spec.id(), handler);
    }

    ActionHandler handler(String id) {
        return handlers.get(id);
    }
}
