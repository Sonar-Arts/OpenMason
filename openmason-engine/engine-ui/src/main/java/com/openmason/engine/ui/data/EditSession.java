package com.openmason.engine.ui.data;

import com.openmason.engine.format.omui.UiValue;
import com.openmason.engine.ui.runtime.Wire;

import java.util.List;

/** A document's staged edits: laid over what the host holds until applied through the root's commit action, or cancelled. */
public record EditSession(UiScope scope) {

    public record Result(boolean accepted, String problem) {
    }

    public Result stage(DataPath path, UiValue value, CallSite site) {
        String problem = Wire.text(scope.call("stage", UiValue.of(path.toString()), value, UiValue.of(site.elementKey()),
            UiValue.of(site.origin().name())));
        return new Result(problem == null, problem);
    }

    public boolean isDirty() {
        return !dirtyRoots().isEmpty();
    }

    public List<String> dirtyRoots() {
        return Wire.list(scope.call("dirty_roots"), Wire::text);
    }

    public List<DataPath> stagedPaths(String root) {
        return paths("staged_paths", root);
    }

    /** Staged members the host changed since. */
    public List<DataPath> conflicts(String root) {
        return paths("edit_conflicts", root);
    }

    private List<DataPath> paths(String op, String root) {
        return Wire.list(scope.call(op, UiValue.of(root)), p -> DataPath.parse(Wire.text(p)));
    }

    /** Why the last apply of this root failed; null when it did not. */
    public String lastError(String root) {
        return Wire.text(scope.call("edit_error", UiValue.of(root)));
    }

    /** Null when there is nothing to apply. */
    public ActionCall apply(String root, CallSite site) {
        return scope.actionCall(scope.call("apply_edits", UiValue.of(root), UiValue.of(site.elementKey()),
            UiValue.of(site.origin().name())), site, root);
    }

    public List<ActionCall> applyAll(CallSite site) {
        return Wire.list(scope.call("apply_all_edits", UiValue.of(site.elementKey()), UiValue.of(site.origin().name())),
            c -> scope.actionCall(c, site, ""));
    }

    public void cancel() {
        scope.call("cancel_edits");
    }

    public void cancel(String root) {
        scope.call("cancel_edits", UiValue.of(root));
    }

    public void cancel(String root, DataPath path) {
        scope.call("cancel_edits", UiValue.of(root), UiValue.of(path.toString()));
    }
}
