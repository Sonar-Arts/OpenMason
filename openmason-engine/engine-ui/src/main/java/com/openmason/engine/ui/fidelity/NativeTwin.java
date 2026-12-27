package com.openmason.engine.ui.fidelity;

import com.openmason.engine.format.omui.OmuiArchive;
import com.openmason.engine.format.omui.UiValue;
import com.openmason.engine.ui.runtime.NativeUi;
import com.openmason.engine.ui.runtime.UiDocumentInstance;
import com.openmason.engine.ui.runtime.UiElement;
import com.openmason.engine.ui.runtime.UiMetrics;
import com.openmason.engine.ui.runtime.UiRect;
import com.openmason.engine.ui.runtime.UiRuntimeContext;
import com.openmason.engine.ui.runtime.UiRuntimeDiagnostic;

import java.util.ArrayList;
import java.util.List;
import java.util.Map;
import java.util.Random;
import java.util.TreeSet;

/**
 * Parity proof of the native UI runtime (OpenMason #5) while the Java one still exists: one document open in both,
 * driven by the same changes, compared element by element. Goes away with the Java runtime.
 */
public final class NativeTwin implements AutoCloseable {

    private static final List<String> STATES = List.of("hover", "active", "focus", "disabled", "checked", "focus-visible");
    private static final Map<String, List<UiValue>> STYLES = Map.of(
        "width", List.of(UiValue.of(40), UiValue.of("50%"), UiValue.of("auto"), UiValue.of("33dpx")),
        "display", List.of(UiValue.of("none"), UiValue.of("flex")),
        "opacity", List.of(UiValue.of(0.5), UiValue.of(7)),
        "translate-x", List.of(UiValue.of(3.3), UiValue.of(-12)),
        "rotate", List.of(UiValue.of(30), UiValue.of(0)),
        "scale", List.of(UiValue.of(1.5), UiValue.of(0)),
        "-sb-layer", List.of(UiValue.of(2), UiValue.of(0)),
        "overflow", List.of(UiValue.of("hidden"), UiValue.of("scroll"), UiValue.of("visible")),
        "flex-direction", List.of(UiValue.of("row"), UiValue.of("column-reverse")),
        "color", List.of(UiValue.of("#FF0000"), UiValue.of("var(--nope)")));

    private final UiDocumentInstance java;
    private final NativeUi nativeUi;
    private int comparisons;

    public NativeTwin(OmuiArchive document, UiRuntimeContext context) {
        java = UiDocumentInstance.instantiate(document, context);
        nativeUi = new NativeUi(document, context, java::find);
    }

    /** Elements compared so far, over all steps. */
    public int comparisons() {
        return comparisons;
    }

    /** Lays both out at {@code m}, applies {@code steps} random changes, and compares after each. */
    public List<String> run(UiMetrics m, int steps, long seed) {
        Random random = new Random(seed);
        List<String> out = new ArrayList<>(compare(m, 0, "first layout"));
        for (int i = 0; i < steps && out.isEmpty(); i++) {
            List<UiElement> all = java.elements();
            String change = change(all.get(random.nextInt(all.size())), random);
            double seconds = random.nextInt(4) == 0 ? 0 : random.nextDouble() * 0.2; // transitions are caught midway
            out.addAll(compare(m, seconds, "step " + i + ": " + change));
        }
        return out;
    }

    private String change(UiElement el, Random random) {
        UiValue key = UiValue.of(el.key());
        switch (random.nextInt(5)) {
            case 0 -> {
                String state = STATES.get(random.nextInt(STATES.size()));
                boolean on = random.nextBoolean();
                el.setState(state, on);
                nativeUi.call(NativeUi.STATE, key, UiValue.of(state), UiValue.of(on));
                return el.key() + " :" + state + " " + on;
            }
            case 1 -> {
                List<String> classes = new ArrayList<>(new TreeSet<>(java.elements().stream()
                    .flatMap(e -> e.classes().stream()).toList()));
                if (classes.isEmpty()) {
                    return "nothing";
                }
                String name = classes.get(random.nextInt(classes.size()));
                boolean on = random.nextBoolean();
                el.toggleClass(name, on);
                nativeUi.call(NativeUi.WRITE, key, UiValue.of("class:" + name), UiValue.of(on));
                return el.key() + " ." + name + " " + on;
            }
            case 2, 3 -> {
                List<String> names = STYLES.keySet().stream().sorted().toList();
                String name = names.get(random.nextInt(names.size()));
                UiValue value = STYLES.get(name).get(random.nextInt(STYLES.get(name).size()));
                el.setStyle(name, value);
                nativeUi.call(NativeUi.WRITE, key, UiValue.of("style:" + name), value);
                return el.key() + " " + name + ": " + value;
            }
            default -> {
                float x = random.nextFloat() * 200;
                float y = random.nextFloat() * 400;
                el.scrollTo(x, y);
                nativeUi.call(NativeUi.SCROLL, key, UiValue.of(x), UiValue.of(y));
                return el.key() + " scrolled to " + x + ", " + y;
            }
        }
    }

    private List<String> compare(UiMetrics m, double seconds, String step) {
        List<String> out = new ArrayList<>();
        java.setMetrics(m);
        java.advanceClock(seconds);
        java.update();
        nativeUi.frame(seconds);
        nativeUi.layout(m);
        List<UiValue> dump = items(nativeUi.call(NativeUi.DUMP));
        List<UiElement> elements = java.elements();
        if (dump.size() != elements.size()) {
            return List.of(step + ": " + elements.size() + " elements, native has " + dump.size());
        }
        for (int i = 0; i < elements.size(); i++) {
            UiElement e = elements.get(i);
            Map<String, UiValue> n = ((UiValue.Obj) dump.get(i)).fields();
            comparisons++;
            check(out, step, e, "key", UiValue.of(e.key()), n.get("key"));
            check(out, step, e, "classes", new TreeSet<>(e.classes()).toString(),
                items(n.get("classes")).stream().map(c -> ((UiValue.Str) c).value()).toList().toString());
            check(out, step, e, "style", e.computedStyle().values(), ((UiValue.Obj) n.get("values")).fields());
            check(out, step, e, "variables", e.computedStyle().customs(), ((UiValue.Obj) n.get("customs")).fields());
            check(out, step, e, "layout rect", numbers(e.layoutRect()), n.get("layout"));
            check(out, step, e, "rect", numbers(e.rect()), n.get("rect"));
            check(out, step, e, "paint bounds", numbers(e.paintBounds()), n.get("bounds"));
            check(out, step, e, "scroll", numbers(e.scrollX(), e.scrollY(), e.maxScrollX(), e.maxScrollY()), n.get("scroll"));
        }
        List<String> findings = java.diagnostics().stream().map(NativeTwin::text).sorted().toList();
        List<String> nativeFindings = items(nativeUi.call(NativeUi.DIAGNOSTICS)).stream().map(d -> String.join(" | ",
            items(d).stream().map(f -> ((UiValue.Str) f).value()).toList())).sorted().toList();
        if (!findings.equals(nativeFindings)) {
            out.add(step + ": findings differ\n    java   " + findings + "\n    native " + nativeFindings);
        }
        for (int i = 0; i < 64; i++) {
            float x = m.viewportWidth() * (i % 8 + 0.37f) / 8;
            float y = m.viewportHeight() * (i / 8 + 0.41f) / 8;
            UiElement hit = java.hitTest(x, y);
            UiValue expected = hit == null ? UiValue.NULL : UiValue.of(hit.key());
            UiValue actual = nativeUi.call(NativeUi.HIT, UiValue.of(x), UiValue.of(y));
            if (!expected.equals(actual)) {
                out.add(step + ": hit at " + x + ", " + y + " is " + expected + ", native " + actual);
            }
        }
        return out;
    }

    private static void check(List<String> out, String step, UiElement e, String what, Object java, Object nativeValue) {
        if (!java.equals(nativeValue)) {
            out.add(step + ": " + e.key() + " " + what + "\n    java   " + java + "\n    native " + nativeValue);
        }
    }

    private static String text(UiRuntimeDiagnostic d) {
        return d.severity() + " | " + d.code() + " | " + d.element() + " | " + d.message();
    }

    private static List<UiValue> items(UiValue v) {
        return v instanceof UiValue.Arr a ? a.items() : List.of(); // an empty array and an empty object encode alike
    }

    private static UiValue numbers(UiRect r) {
        return numbers(r.x(), r.y(), r.width(), r.height());
    }

    private static UiValue numbers(float... values) {
        List<UiValue> out = new ArrayList<>();
        for (float v : values) {
            out.add(UiValue.of(v));
        }
        return new UiValue.Arr(out);
    }

    @Override
    public void close() {
        nativeUi.close();
        java.close();
    }
}
