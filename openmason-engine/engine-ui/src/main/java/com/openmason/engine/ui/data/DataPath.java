package com.openmason.engine.ui.data;

/** Where a value is below a data root, as documents write it: {@code session.players[1].name}. */
public record DataPath(String text) {

    @Override
    public String toString() {
        return text;
    }
}
