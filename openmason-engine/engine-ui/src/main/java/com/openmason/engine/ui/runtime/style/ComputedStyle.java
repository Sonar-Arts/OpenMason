package com.openmason.engine.ui.runtime.style;

import com.openmason.engine.format.omui.UiBezier;
import com.openmason.engine.format.omui.UiEasing;
import com.openmason.engine.format.omui.UiStyleSheet;
import com.openmason.engine.format.omui.UiValue;
import com.openmason.engine.ui.runtime.Wire;

import java.util.HashMap;
import java.util.List;
import java.util.Map;
import java.util.Objects;

/**
 * The resolved style of one element: every declared or inherited property with
 * {@code var()} substituted, the custom properties visible to its subtree, and the
 * transition each property would animate with. Immutable; recomputed on invalidation.
 */
public final class ComputedStyle {

    public static final ComputedStyle INITIAL = new ComputedStyle(Map.of(), Map.of(), Map.of());

    private final Map<String, UiValue> values;
    private final Map<String, UiValue> customs;
    private final Map<String, UiStyleSheet.StyleTransition> transitions;

    public ComputedStyle(Map<String, UiValue> values, Map<String, UiValue> customs,
                         Map<String, UiStyleSheet.StyleTransition> transitions) {
        this.values = Map.copyOf(values);
        this.customs = Map.copyOf(customs);
        this.transitions = Map.copyOf(transitions);
    }

    /** What the native cascade answers. */
    public static ComputedStyle read(UiValue v) {
        Map<String, UiStyleSheet.StyleTransition> transitions = new HashMap<>();
        for (UiValue t : Wire.items(Wire.get(v, "transitions"))) {
            List<UiValue> b = Wire.items(Wire.get(t, "bezier"));
            String property = Wire.text(Wire.get(t, "property"));
            transitions.put(property, new UiStyleSheet.StyleTransition(property, Wire.number(Wire.get(t, "duration")),
                easing(Wire.text(Wire.get(t, "easing"))), Wire.number(Wire.get(t, "delay")),
                b.size() != 4 ? null : new UiBezier(Wire.number(b.get(0)), Wire.number(b.get(1)), Wire.number(b.get(2)),
                    Wire.number(b.get(3))), Map.of()));
        }
        return new ComputedStyle(Wire.fields(Wire.get(v, "values")), Wire.fields(Wire.get(v, "customs")), transitions);
    }

    private static UiEasing easing(String wire) {
        for (UiEasing e : UiEasing.values()) {
            if (e.wire().equals(wire)) {
                return e;
            }
        }
        return UiEasing.LINEAR;
    }

    /** @return the property's value, or {@code null} when neither declared nor inherited */
    public UiValue get(String property) {
        return values.get(property);
    }

    public Map<String, UiValue> values() {
        return values;
    }

    /** Custom properties ({@code --name}) visible at this element, already resolved. */
    public Map<String, UiValue> customs() {
        return customs;
    }

    /** The transition the winning rules declare for {@code property} ({@code all} included), or null. */
    public UiStyleSheet.StyleTransition transition(String property) {
        UiStyleSheet.StyleTransition t = transitions.get(property);
        return t != null ? t : transitions.get("all");
    }

    public double number(String property, double fallback) {
        return StyleValues.number(values.get(property), fallback);
    }

    public String keyword(String property, String fallback) {
        return StyleValues.keyword(values.get(property), fallback);
    }

    /** {@code display: none}: the element and its subtree take no space and never paint or hit. */
    public boolean collapsed() {
        return "none".equals(keyword("display", "flex"));
    }

    @Override
    public boolean equals(Object o) {
        return o instanceof ComputedStyle c && values.equals(c.values) && customs.equals(c.customs)
            && transitions.equals(c.transitions);
    }

    @Override
    public int hashCode() {
        return Objects.hash(values, customs, transitions);
    }

    @Override
    public String toString() {
        return "ComputedStyle" + values;
    }
}
