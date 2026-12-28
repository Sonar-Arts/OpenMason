package com.openmason.engine.ui.assets.edit;

import com.openmason.engine.format.omui.UiBytes;

import java.util.Objects;

/**
 * One reversible project file change made by an asset command.
 *
 * @param path     project-relative path
 * @param previous bytes before the change, {@code null} when the file did not exist
 * @param next     bytes after the change, {@code null} when the change deletes the file
 */
public record ProjectWrite(String path, UiBytes previous, UiBytes next) {

    public ProjectWrite {
        Objects.requireNonNull(path, "path");
    }
}
