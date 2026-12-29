package com.openmason.main.systems.layout;

import com.openmason.api.Contributions;
import com.openmason.api.workspace.WorkspaceDescriptor;

/** The fixed built-in workspaces and one that can be closed, for state/tab-strip tests. */
public final class WorkspaceFixtures {

    /** A workspace beside the Scene one, by the name projects have for it. */
    public static final String UI = "UI";

    /** The closable one. */
    public static final String TOOL = "TOOL";

    private WorkspaceFixtures() {
    }

    /** Scene, UI and the closable workspace, in tab order, with empty docks. */
    public static Contributions<WorkspaceDescriptor> builtins() {
        Contributions<WorkspaceDescriptor> c = new Contributions<>("workspace", WorkspaceDescriptor::id);
        c.register("test", WorkspaceDescriptor.builder(BuiltinWorkspaces.MODELING, "Scene").build());
        c.register("test", WorkspaceDescriptor.builder(UI, "UI").build());
        c.register("test", WorkspaceDescriptor.builder(TOOL, "Tool").closable(true)
                .minSize(900f, 560f).build());
        return c;
    }

    public static WorkspaceState state() {
        return new WorkspaceState(builtins());
    }
}
