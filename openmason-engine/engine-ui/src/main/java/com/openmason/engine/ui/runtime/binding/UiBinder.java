package com.openmason.engine.ui.runtime.binding;

import com.openmason.engine.format.omui.UiManifest;
import com.openmason.engine.format.omui.UiValue;
import com.openmason.engine.ui.data.ActionCall;
import com.openmason.engine.ui.data.CallSite;
import com.openmason.engine.ui.data.UiHost;
import com.openmason.engine.ui.data.UiScope;
import com.openmason.engine.ui.runtime.UiDocumentInstance;
import com.openmason.engine.ui.runtime.UiElement;
import com.openmason.engine.ui.runtime.Wire;

import java.util.List;
import java.util.Map;
import java.util.Objects;
import java.util.stream.Collectors;

/** Connects a document's declarative bindings to a host (docs/ui-program/ui-data-binding.md). */
public final class UiBinder implements AutoCloseable {

    private final UiDocumentInstance ui;
    private final UiScope scope;

    private UiBinder(UiDocumentInstance ui, UiScope scope) {
        this.ui = ui;
        this.scope = scope;
    }

    /**
     * Once per document. It sees the contracts its manifest declares, at the versions it declares.
     *
     * @throws IllegalStateException when the document is bound already
     */
    public static UiBinder open(UiDocumentInstance ui, UiHost host, UiConverters converters) {
        Map<String, Integer> declared = ui.document().manifest().hostApis().stream()
            .collect(Collectors.toMap(UiManifest.HostRequirement::id, UiManifest.HostRequirement::version, Math::max));
        return new UiBinder(ui, host.openScope(ui, declared, Objects.requireNonNullElse(converters, UiConverters.NONE)));
    }

    public UiDocumentInstance instance() {
        return ui;
    }

    public UiScope scope() {
        return scope;
    }

    /** Null when the target is not bound. */
    public BindingStatus status(String key, String target) {
        UiElement el = ui.find(key);
        return el == null ? null : BindingStatus.read(ui.call("binding_status", el.handle(), UiValue.of(target)));
    }

    /** Null when the element is no bound list. */
    public ListBinding list(String key) {
        UiElement el = ui.find(key);
        return el != null && Wire.flag(ui.call("is_list", el.handle())) ? new ListBinding(el) : null;
    }

    /** Subscriptions on data the bindings hold themselves: rows' items, components' parameters. */
    public int localListenerCount() {
        return scope.isClosed() ? 0 : Wire.whole(Wire.item(ui.call("watch_count"), 1));
    }

    public List<ActionCall> applyEdits(String elementKey) {
        return scope.edits().applyAll(scope.site(elementKey, CallSite.Origin.HOST));
    }

    /** Drops the draft and every edit in progress. */
    public void revertEdits() {
        ui.call("revert_edits");
    }

    /** After an update: list windows follow the laid-out viewport. {@code UiDocumentView.layout} does it. */
    public void sync() {
        ui.call("lists_sync");
    }

    public boolean isClosed() {
        return scope.isClosed();
    }

    /** Releases the host's data and cancels pending calls. */
    @Override
    public void close() {
        if (!scope.isClosed() && !ui.isClosed()) {
            ui.call("close");
        }
        scope.close();
    }
}
