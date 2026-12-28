package com.openmason.main.systems.animgraph;

import java.nio.file.Path;
import java.util.Optional;
import java.util.function.Supplier;

/**
 * The animation graph the {@code animgraph_*} MCP tools have open (OpenMason #164): one session with its native undo history.
 * GL- and ImGui-free (works headless for tests). Main thread only.
 */
public final class AnimGraphSessions {

    private AnimGraphSession current;
    private Supplier<Path> projectRoot = () -> null;

    public void setProjectRoot(Supplier<Path> projectRoot) {
        this.projectRoot = projectRoot == null ? () -> null : projectRoot;
    }

    public Path projectRoot() {
        return projectRoot.get();
    }

    public Optional<AnimGraphSession> current() {
        return Optional.ofNullable(current);
    }

    /** The current document, or an error naming how to get one. */
    public AnimGraphSession require() {
        if (current == null) {
            throw new IllegalStateException("no animation graph is open: animgraph_new or animgraph_open first");
        }
        return current;
    }

    /** Makes {@code doc} current, closing the previous one (callers ask about unsaved changes first). */
    public void replace(AnimGraphSession doc) {
        if (current != null && current != doc) {
            current.close();
        }
        current = doc;
        if (doc != null) {
            doc.setProjectRoot(projectRoot.get());
        }
    }

    /** Closes the current document. */
    public void close() {
        replace(null);
    }
}
