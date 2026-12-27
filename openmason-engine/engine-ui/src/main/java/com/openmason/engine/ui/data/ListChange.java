package com.openmason.engine.ui.data;

import com.openmason.engine.format.omui.UiValue;
import com.openmason.engine.ui.runtime.Wire;

/**
 * One incremental edit of a collection (#289), in the order it was applied: a list view
 * replays these instead of rebuilding its rows, so row state (focus, scroll, an open tooltip)
 * survives unrelated changes. Indices refer to the list as it was just before the change.
 */
public sealed interface ListChange {

    record Inserted(int index, UiValue item) implements ListChange {
    }

    record Removed(int index, String id) implements ListChange {
    }

    /** The item at {@code index} kept its identity but its content changed. */
    record Updated(int index, UiValue item) implements ListChange {
    }

    record Moved(int from, int to) implements ListChange {
    }

    /** Too much changed to describe incrementally; re-read the whole list. */
    record Reset() implements ListChange {
    }

    ListChange RESET = new Reset();

    /** As it crosses to the native scope. */
    default UiValue wire() {
        return switch (this) {
            case Inserted c -> Wire.array(UiValue.of("insert"), UiValue.of(c.index()), c.item());
            case Removed c -> Wire.array(UiValue.of("remove"), UiValue.of(c.index()));
            case Updated c -> Wire.array(UiValue.of("update"), UiValue.of(c.index()), c.item());
            case Moved c -> Wire.array(UiValue.of("move"), UiValue.of(c.from()), UiValue.of(c.to()));
            case Reset r -> throw new IllegalStateException("a replaced list crosses as its new state");
        };
    }

    static ListChange read(UiValue v) {
        java.util.List<UiValue> c = Wire.items(v);
        int index = Wire.whole(c.get(1));
        return switch (Wire.text(c.get(0))) {
            case "insert" -> new Inserted(index, c.get(2));
            case "remove" -> new Removed(index, null);
            case "update" -> new Updated(index, c.get(2));
            default -> new Moved(index, Wire.whole(c.get(2)));
        };
    }
}
