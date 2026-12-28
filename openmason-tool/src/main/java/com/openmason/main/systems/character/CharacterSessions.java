package com.openmason.main.systems.character;

import java.nio.file.Path;
import java.util.Optional;
import java.util.function.Supplier;

/**
 * The character the {@code char_*} MCP tools have open (OpenMason #163): one document with its native undo history.
 * GL- and ImGui-free (works headless for tests). Main thread only.
 */
public final class CharacterSessions {

    private CharacterDocument current;
    private Supplier<Path> projectRoot = () -> null;

    public void setProjectRoot(Supplier<Path> projectRoot) {
        this.projectRoot = projectRoot == null ? () -> null : projectRoot;
    }

    public Path projectRoot() {
        return projectRoot.get();
    }

    public Optional<CharacterDocument> current() {
        return Optional.ofNullable(current);
    }

    /** The current document, or an error naming how to get one. */
    public CharacterDocument require() {
        if (current == null) {
            throw new IllegalStateException("no character is open: char_open a model or an .omchar first");
        }
        return current;
    }

    /** Makes {@code doc} current, closing the previous one (callers ask about unsaved changes first). */
    public void replace(CharacterDocument doc) {
        if (current != null && current != doc) {
            current.close();
        }
        current = doc;
    }

    /** Closes the current document. */
    public void close() {
        replace(null);
    }
}
