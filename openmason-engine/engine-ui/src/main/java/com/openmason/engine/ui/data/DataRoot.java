package com.openmason.engine.ui.data;

import com.openmason.engine.format.omui.UiValue;
import com.openmason.engine.ui.runtime.Wire;

import java.util.Objects;

/**
 * A registered top-level data source (#289): the first segment of an absolute path
 * ({@code session} in {@code session.online}).
 *
 * @param edit how two-way bindings edit it, or {@code null} when it is read-only
 */
public record DataRoot(String name, DataSource source, HostContract contract, EditPolicy edit) {

    public DataRoot {
        Objects.requireNonNull(name, "name");
        Objects.requireNonNull(source, "source");
        Objects.requireNonNull(contract, "contract");
    }

    /** As data: {@code {contract, type, commit?}}. */
    UiValue wire() {
        return Wire.object("contract", UiValue.of(contract.id()), "type", source.type().wire(),
            "commit", edit == null ? null : UiValue.of(edit.commitAction()));
    }

    public boolean editable() {
        return edit != null;
    }
}
