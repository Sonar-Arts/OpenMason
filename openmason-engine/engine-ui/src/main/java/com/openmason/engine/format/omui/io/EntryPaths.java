package com.openmason.engine.format.omui.io;

/** Which names an archive entry, or a file of a project, may have (wire contract section 2.1): native. */
public final class EntryPaths {

    private EntryPaths() {
    }

    /** Why {@code name} is unusable, or null. */
    public static String problem(String name) {
        return NativeAuthor.ask(String.class, "path_problem", name);
    }
}
