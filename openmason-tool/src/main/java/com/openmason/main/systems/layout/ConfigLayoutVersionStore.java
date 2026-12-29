package com.openmason.main.systems.layout;

import com.openmason.main.omConfig;

import java.util.Objects;

/**
 * Per-workspace layout versions in the app config ({@code ui.layout.workspace.<id>.version}),
 * seeded on first read from the keys the built-in builders used before #379, so nobody gets an
 * extra rebuild from the migration: Scene from {@code ui.layout.main.version}. Any other workspace without a record counts
 * as version 1 (the UI workspace never had a version; a brand-new workspace has no saved
 * arrangement, so it is built regardless).
 */
public final class ConfigLayoutVersionStore implements WorkspaceLayouts.VersionStore {

    private final omConfig config;

    public ConfigLayoutVersionStore(omConfig config) {
        this.config = Objects.requireNonNull(config, "config");
    }

    @Override
    public int stored(String workspaceId) {
        int recorded = config.getWorkspaceLayoutVersion(workspaceId);
        if (recorded >= 0) {
            return recorded;
        }
        return BuiltinWorkspaces.MODELING.equals(workspaceId) ? config.getMainLayoutVersion() : 1;
    }

    @Override
    public void store(String workspaceId, int version) {
        config.setWorkspaceLayoutVersion(workspaceId, version);
        config.saveConfiguration();
    }
}
