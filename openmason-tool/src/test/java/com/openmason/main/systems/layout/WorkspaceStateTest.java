package com.openmason.main.systems.layout;

import org.junit.jupiter.api.Test;

import java.util.ArrayList;
import java.util.List;
import java.util.Set;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertFalse;
import static org.junit.jupiter.api.Assertions.assertTrue;

/**
 * The main window's Scene | UI | Tool tabs: switching, popping tabs out, the one-tab-stays rule,
 * and the closable Tool tab's open/close lifecycle.
 */
class WorkspaceStateTest {

    @Test
    void sceneIsTheFrontTabOfAFreshSession() {
        WorkspaceState s = WorkspaceFixtures.state();
        assertEquals(BuiltinWorkspaces.MODELING, s.current());
        assertEquals("Scene", "Scene");
        assertTrue(s.detached().isEmpty());
    }

    @Test
    void eitherTabMayLeaveButTheLastOneStays() {
        WorkspaceState s = WorkspaceFixtures.state();
        assertTrue(s.canDetach(BuiltinWorkspaces.MODELING));
        assertTrue(s.detach(BuiltinWorkspaces.MODELING), "Scene can pop out while UI stays");
        assertEquals(WorkspaceFixtures.UI, s.current(), "the main window falls back to the remaining tab");
        assertFalse(s.canDetach(WorkspaceFixtures.UI));
        assertFalse(s.detach(WorkspaceFixtures.UI), "UI is now the only tab in the main window");
        assertEquals(Set.of(BuiltinWorkspaces.MODELING), s.detached());
        assertEquals(WorkspaceFixtures.UI, s.current());
    }

    @Test
    void askingForADetachedTabRaisesItsWindow() {
        WorkspaceState s = WorkspaceFixtures.state();
        List<String> fired = new ArrayList<>();
        s.addListener(fired::add);
        s.set(WorkspaceFixtures.UI);
        s.detach(WorkspaceFixtures.UI);
        assertEquals(BuiltinWorkspaces.MODELING, s.current());
        assertTrue(s.takeFocusRequest(WorkspaceFixtures.UI), "a fresh pop-out takes focus");
        assertFalse(s.takeFocusRequest(WorkspaceFixtures.UI), "one-shot");

        s.set(WorkspaceFixtures.UI); // e.g. opening a .omui from the Project Browser
        assertEquals(BuiltinWorkspaces.MODELING, s.current(), "a detached tab never comes back by itself");
        assertTrue(s.takeFocusRequest(WorkspaceFixtures.UI));
        assertFalse(s.takeFocusRequest(BuiltinWorkspaces.MODELING));
        assertEquals(List.of(WorkspaceFixtures.UI, BuiltinWorkspaces.MODELING), fired);
    }

    @Test
    void dockingBackChoosesWhetherTheTabTakesTheFront() {
        WorkspaceState s = WorkspaceFixtures.state();
        s.detach(WorkspaceFixtures.UI);
        s.attach(WorkspaceFixtures.UI, false); // the window's close button
        assertFalse(s.isDetached(WorkspaceFixtures.UI));
        assertEquals(BuiltinWorkspaces.MODELING, s.current());

        s.detach(BuiltinWorkspaces.MODELING);
        s.attach(BuiltinWorkspaces.MODELING, true); // "Dock Back"
        assertEquals(BuiltinWorkspaces.MODELING, s.current());
        assertFalse(s.takeFocusRequest(BuiltinWorkspaces.MODELING), "no stale focus request for a window that is gone");
    }

    @Test
    void restoreAppliesTabAndDetachedTogetherAndNeverEmptiesTheMainWindow() {
        WorkspaceState s = WorkspaceFixtures.state();
        List<String> fired = new ArrayList<>();
        s.addListener(fired::add);
        s.restore(WorkspaceFixtures.UI, List.of(WorkspaceFixtures.UI));
        assertTrue(s.isDetached(WorkspaceFixtures.UI));
        assertEquals(BuiltinWorkspaces.MODELING, s.current(), "a detached tab is never also the main window's front");
        assertEquals(1, fired.size());

        s.restore(WorkspaceFixtures.UI, List.of(WorkspaceFixtures.UI, BuiltinWorkspaces.MODELING));
        assertEquals(Set.of(BuiltinWorkspaces.MODELING), s.detached(), "a record detaching everything keeps its front tab");
        assertEquals(WorkspaceFixtures.UI, s.current());

        s.restore(WorkspaceFixtures.UI, List.of(BuiltinWorkspaces.MODELING));
        assertEquals(2, fired.size(), "an unchanged restore does not notify");
    }

    @Test
    void theToolTabOnlyExistsWhileOpen() {
        WorkspaceState s = WorkspaceFixtures.state();
        assertFalse(s.isOpen(WorkspaceFixtures.TOOL), "a fresh session has no Tool tab");
        assertTrue(s.descriptor(WorkspaceFixtures.TOOL).orElseThrow().closable());
        assertFalse(s.descriptor(BuiltinWorkspaces.MODELING).orElseThrow().closable()
                || s.descriptor(WorkspaceFixtures.UI).orElseThrow().closable());
        assertFalse(s.canDetach(WorkspaceFixtures.TOOL));
        s.set(WorkspaceFixtures.TOOL);
        assertEquals(BuiltinWorkspaces.MODELING, s.current(), "a closed tab cannot be brought forward");
        assertFalse(s.detach(WorkspaceFixtures.TOOL));

        s.open(WorkspaceFixtures.TOOL);
        assertTrue(s.isOpen(WorkspaceFixtures.TOOL));
        assertEquals(WorkspaceFixtures.TOOL, s.current(), "opening brings the tab to the front");

        assertTrue(s.close(WorkspaceFixtures.TOOL));
        assertFalse(s.isOpen(WorkspaceFixtures.TOOL));
        assertEquals(BuiltinWorkspaces.MODELING, s.current());
        assertFalse(s.close(WorkspaceFixtures.TOOL), "closing twice changes nothing");
        assertFalse(s.close(WorkspaceFixtures.UI), "fixed tabs never close");
        assertTrue(s.isOpen(WorkspaceFixtures.UI));
    }

    @Test
    void anOpenToolTabCountsTowardTheOneTabStaysRule() {
        WorkspaceState s = WorkspaceFixtures.state();
        s.open(WorkspaceFixtures.TOOL);
        assertTrue(s.detach(BuiltinWorkspaces.MODELING));
        assertTrue(s.detach(WorkspaceFixtures.UI), "Tool keeps the main window occupied");
        assertEquals(WorkspaceFixtures.TOOL, s.current());
        assertFalse(s.canDetach(WorkspaceFixtures.TOOL));

        s.close(WorkspaceFixtures.TOOL);
        assertFalse(s.isDetached(BuiltinWorkspaces.MODELING), "closing the last main-window tab docks Scene back");
        assertTrue(s.isDetached(WorkspaceFixtures.UI));
        assertEquals(BuiltinWorkspaces.MODELING, s.current());
    }

    @Test
    void theEditorOnlyEndsWhenExplicitlyClosedAndReopensInTheMainWindow() {
        WorkspaceState s = WorkspaceFixtures.state();
        s.open(WorkspaceFixtures.TOOL);
        assertTrue(s.detach(WorkspaceFixtures.TOOL));
        assertTrue(s.takeFocusRequest(WorkspaceFixtures.TOOL));
        assertEquals(BuiltinWorkspaces.MODELING, s.current());

        s.attach(WorkspaceFixtures.TOOL, true); // its popped-out window's close button
        assertTrue(s.isOpen(WorkspaceFixtures.TOOL), "closing the window does not end the editor");
        assertFalse(s.isDetached(WorkspaceFixtures.TOOL));
        assertEquals(WorkspaceFixtures.TOOL, s.current(), "it lands back at the front of the main window");

        s.detach(WorkspaceFixtures.TOOL);
        assertTrue(s.close(WorkspaceFixtures.TOOL)); // the popped-out tab button's close icon
        assertFalse(s.isDetached(WorkspaceFixtures.TOOL));
        assertFalse(s.takeFocusRequest(WorkspaceFixtures.TOOL), "no stale focus request for a closed tab");

        s.open(WorkspaceFixtures.TOOL);
        assertFalse(s.isDetached(WorkspaceFixtures.TOOL), "a reopened editor always starts in the main window");
        assertEquals(WorkspaceFixtures.TOOL, s.current());
    }

    @Test
    void reopeningAnOpenTabRaisesIt() {
        WorkspaceState s = WorkspaceFixtures.state();
        s.open(WorkspaceFixtures.TOOL);
        s.set(WorkspaceFixtures.UI);
        s.open(WorkspaceFixtures.TOOL); // e.g. from the Tools menu while the tab is open behind UI
        assertEquals(WorkspaceFixtures.TOOL, s.current());
        s.detach(WorkspaceFixtures.TOOL);
        s.takeFocusRequest(WorkspaceFixtures.TOOL);
        s.open(WorkspaceFixtures.TOOL);
        assertTrue(s.takeFocusRequest(WorkspaceFixtures.TOOL), "a popped-out editor raises its window");
    }

    @Test
    void restoreNeverOpensOrClosesTheEditor() {
        WorkspaceState s = WorkspaceFixtures.state();
        s.restore(WorkspaceFixtures.TOOL, List.of(WorkspaceFixtures.TOOL));
        assertFalse(s.isOpen(WorkspaceFixtures.TOOL));
        assertEquals(BuiltinWorkspaces.MODELING, s.current(), "a closed front tab falls back to Scene");
        assertTrue(s.detached().isEmpty(), "a closed tab in the record is ignored");

        s.open(WorkspaceFixtures.TOOL);
        assertFalse(s.isDetached(WorkspaceFixtures.TOOL));

        s.restore(WorkspaceFixtures.UI, List.of(WorkspaceFixtures.TOOL, BuiltinWorkspaces.MODELING));
        assertTrue(s.isOpen(WorkspaceFixtures.TOOL), "a restore never closes an open editor");
        assertEquals(Set.of(WorkspaceFixtures.TOOL, BuiltinWorkspaces.MODELING), s.detached());
        assertEquals(WorkspaceFixtures.UI, s.current());
    }

    @Test
    void aCloseGuardHoldsTheUsersCloseUntilItProceeds() {
        WorkspaceState s = WorkspaceFixtures.state();
        s.open(WorkspaceFixtures.TOOL);
        List<Runnable> held = new ArrayList<>();
        s.setCloseGuard(WorkspaceFixtures.TOOL, proceed -> {
            held.add(proceed);
            return false; // e.g. asking about unsaved changes
        });

        assertFalse(s.requestClose(WorkspaceFixtures.TOOL));
        assertTrue(s.isOpen(WorkspaceFixtures.TOOL), "still open while the guard asks");

        held.get(0).run(); // the user answered Save / Don't Save
        assertFalse(s.isOpen(WorkspaceFixtures.TOOL));
    }

    @Test
    void aGuardThatAllowsClosesAtOnceAndFixedTabsNeverClose() {
        WorkspaceState s = WorkspaceFixtures.state();
        s.open(WorkspaceFixtures.TOOL);
        s.setCloseGuard(WorkspaceFixtures.TOOL, proceed -> true);
        assertTrue(s.requestClose(WorkspaceFixtures.TOOL));
        assertFalse(s.isOpen(WorkspaceFixtures.TOOL));

        assertFalse(s.requestClose(BuiltinWorkspaces.MODELING));
        assertTrue(s.isOpen(BuiltinWorkspaces.MODELING));
        s.setCloseGuard(WorkspaceFixtures.TOOL, null);
        s.open(WorkspaceFixtures.TOOL);
        assertTrue(s.requestClose(WorkspaceFixtures.TOOL), "no guard: closes as before");
    }
}
