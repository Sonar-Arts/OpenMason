package com.openmason.engine.ui.runtime.binding;

import com.openmason.engine.format.omui.UiValue;
import com.openmason.engine.ui.runtime.UiElement;
import com.openmason.engine.ui.runtime.Wire;

import java.util.List;

/** A {@code ListView} bound to a collection. Virtualized (with an {@code itemHeight}), only the visible rows exist. */
public record ListBinding(UiElement view) {

    private UiValue get(String field) {
        return Wire.get(view.owner().call("list", view.handle()), field);
    }

    public BindingStatus status() {
        return BindingStatus.read(get("status"));
    }

    public List<UiValue> items() {
        return Wire.items(get("items"));
    }

    /** In order; of a virtualized list the realized ones. */
    public List<UiElement> rows() {
        return view.owner().elements(get("rows"));
    }

    public boolean isVirtualized() {
        return Wire.flag(get("virtualized"));
    }

    public int columns() {
        return Wire.whole(get("columns"));
    }

    /** Of the first item a row shows. */
    public int firstVisibleIndex() {
        return Wire.whole(get("first"));
    }

    /** Null while nothing is selected. */
    public UiValue selectedItem() {
        UiValue v = get("selected");
        return v instanceof UiValue.Null ? null : v;
    }

    /** Out of range: nothing is selected. */
    public void select(int index) {
        view.owner().call("list_select", view.handle(), UiValue.of(index));
    }
}
