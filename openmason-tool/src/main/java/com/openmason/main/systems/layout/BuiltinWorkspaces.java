package com.openmason.main.systems.layout;

/**
 * Ids of the built-in workspaces. The stored name stays {@code MODELING} so older projects (their {@code uiEditor.workspace}/{@code detached} fields) and saved dock
 * layouts keep resolving.
 */
public final class BuiltinWorkspaces {

    /** The Scene workspace: models, textures and scenes; always there, the fallback front tab. */
    public static final String MODELING = "MODELING";

    private BuiltinWorkspaces() {
    }
}
