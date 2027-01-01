package com.openmason.engine.ui.runtime;

import com.openmason.engine.ui.data.UiHost;
import com.openmason.engine.ui.data.UiValue;
import com.openmason.engine.ui.masonry.MClipboard;
import com.openmason.engine.ui.paint.Canvas;
import com.openmason.engine.ui.paint.Typeface;
import com.openmason.engine.ui.runtime.anim.UiClocks;

import java.lang.ref.Reference;
import java.lang.ref.WeakReference;
import java.util.HashMap;
import java.util.List;
import java.util.Map;
import java.util.Objects;
import java.util.function.Function;
import java.util.function.Supplier;
import java.util.regex.Pattern;
import java.util.regex.PatternSyntaxException;

/**
 * One running document. The runtime is native (docs/ui-program/ui-native.md); this is how Java holds it, and where what
 * it asks its host is answered. UI thread only.
 */
public final class UiDocumentInstance implements AutoCloseable {

    /** What one update did. */
    public record UpdateStats(int stylesResolved, int recordsPushed, int remeasured, int rectsChanged,
                              boolean laidOut) {
        static UpdateStats read(UiValue v) {
            return new UpdateStats(Wire.whole(Wire.item(v, 0)), Wire.whole(Wire.item(v, 1)), Wire.whole(Wire.item(v, 2)),
                Wire.whole(Wire.item(v, 3)), Wire.flag(Wire.item(v, 4)));
        }
    }

    private final Map<String, Function<UiValue, ?>> answers = new HashMap<>();
    private final Map<Long, WeakReference<UiElement>> elements = new HashMap<>();
    private int sweepAt = 256;
    private final Supplier<Typeface> typeface;
    private final UiClocks clocks = new UiClocks(this);
    private final NativeUi nativeUi;
    private UiHost host; // held while the document reads its data
    private Typeface shownTypeface;
    private UiMetrics metrics = UiMetrics.of(0, 0, 1);
    private UiPreferences preferences = UiPreferences.DEFAULTS;

    UiDocumentInstance(UiDocument document, Map<String, Object> setup, Supplier<Typeface> typeface) {
        this.typeface = typeface;
        answer("read", path -> UiContent.read(document.content().opener(), Wire.text(path)));
        answer("matches", UiDocumentInstance::matches);
        answer("copy", text -> {
            MClipboard.write(Wire.text(text));
            return null;
        });
        answer("paste", nothing -> MClipboard.read());
        try {
            nativeUi = new NativeUi(document.address(), setup, this::ask);
        } finally {
            Reference.reachabilityFence(document);
        }
    }

    // ── the native side ─────────────────────────────────────────────────────

    /** Runs a native operation; native/paint/src/ui_abi.cpp lists them. A closed document answers nothing. */
    public UiValue call(String op, UiValue... args) {
        return isClosed() ? UiValue.NULL : nativeUi.call(op, args);
    }

    /** Answers one of the runtime's questions (mason/ui.h). The last one to say so answers. */
    public void answer(String question, Function<UiValue, ?> answer) {
        answers.put(question, answer);
    }

    private Object ask(String question, UiValue about) {
        Function<UiValue, ?> a = answers.get(question);
        return a == null ? null : a.apply(about);
    }

    /** The element a native handle names; null for none. */
    public UiElement element(UiValue handle) {
        if (!(handle instanceof UiValue.Num n)) {
            return null;
        }
        WeakReference<UiElement> known = elements.get((long) n.value());
        UiElement el = known == null ? null : known.get();
        if (el == null) {
            el = new UiElement(this, handle);
            elements.put((long) n.value(), new WeakReference<>(el));
            if (elements.size() > sweepAt) {
                elements.values().removeIf(w -> w.get() == null);
                sweepAt = Math.max(256, 2 * elements.size());
            }
        }
        return el;
    }

    public List<UiElement> elements(UiValue handles) {
        return Wire.list(handles, this::element);
    }

    // ── tree ────────────────────────────────────────────────────────────────

    public UiElement root() {
        return element(call("root"));
    }

    public int elementCount() {
        return Wire.items(call("elements")).size();
    }

    /** Every element, parents before their children. */
    public List<UiElement> elements() {
        return elements(call("elements"));
    }

    public UiElement find(String key) {
        return key == null ? null : element(call("find", UiValue.of(key)));
    }

    /** The first element a selector matches, or null. */
    public UiElement q(String selector) {
        List<UiElement> all = qAll(selector);
        return all.isEmpty() ? null : all.getFirst();
    }

    /** @throws IllegalArgumentException for a selector that does not parse */
    public List<UiElement> qAll(String selector) {
        return elements(call("select", UiValue.of(selector)));
    }

    /** The topmost element that takes the pointer there, or null. */
    public UiElement hitTest(float x, float y) {
        return element(call("hit", UiValue.of(x), UiValue.of(y)));
    }

    // ── host and versions ───────────────────────────────────────────────────

    /** Its bindings, scripts and graphs see {@code host}'s data and actions, at the contracts it declares. */
    void bind(UiHost to) {
        host = Objects.requireNonNull(to, "host");
        call("bind_host", UiValue.of(to.address()));
    }

    /**
     * {@code version} in place of the open one: elements whose key survives keep their state, code-behind its globals.
     *
     * @throws UiActivationException when {@code host} cannot run it: then nothing changed
     */
    public void replace(UiDocument version, UiHost host) {
        UiValue refused;
        try {
            refused = nativeUi.replace(version.address(), host.address());
        } finally {
            Reference.reachabilityFence(version);
            Reference.reachabilityFence(host);
        }
        if (refused != null) {
            throw UiActivationException.of(refused);
        }
    }

    // ── findings ────────────────────────────────────────────────────────────

    public List<UiRuntimeDiagnostic> diagnostics() {
        return Wire.list(call("diagnostics"), v -> {
            List<UiValue> d = Wire.items(v);
            return new UiRuntimeDiagnostic(UiRuntimeDiagnostic.Severity.valueOf(Wire.text(d.get(0))),
                UiRuntimeDiagnostic.Code.valueOf(Wire.text(d.get(1))), Wire.text(d.get(2)), Wire.text(d.get(3)));
        });
    }

    /** Records a finding of a host; the same one twice counts once. */
    public void reportDiagnostic(UiRuntimeDiagnostic d) {
        call("report", UiValue.of(d.severity().name()), UiValue.of(d.code().name()), UiValue.of(d.element()),
            UiValue.of(d.message()));
    }

    // ── metrics and update ──────────────────────────────────────────────────

    public UiMetrics metrics() {
        return metrics;
    }

    public void setMetrics(UiMetrics m) {
        metrics = Objects.requireNonNull(m, "metrics");
        call("metrics", UiValue.of(m.viewportWidth()), UiValue.of(m.viewportHeight()), UiValue.of(m.uiScale()),
            UiValue.of(m.pixelRatio()));
    }

    /** The player's accessibility preferences. */
    public UiPreferences preferences() {
        return preferences;
    }

    public void setPreferences(UiPreferences p) {
        preferences = Objects.requireNonNull(p, "preferences");
        call("preferences", UiValue.of(p.reducedMotion()), UiValue.of(p.textScale()));
    }

    /**
     * Styles, layout and placement of what changed. A host with input and bindings calls {@code UiDocumentView.layout},
     * which does all of a frame in order.
     */
    public UpdateStats update() {
        if (isClosed()) {
            return UpdateStats.read(UiValue.NULL);
        }
        showTypeface();
        return UpdateStats.read(call("update"));
    }

    /** One host frame's layout with everything that follows it: input, lists, scripts. */
    void layout(UiMetrics m) {
        metrics = m;
        showTypeface();
        nativeUi.layout(m);
    }

    /** The host's own typeface, for text without a font style: hosts load theirs when they can. */
    private void showTypeface() {
        Typeface now = typeface == null ? null : typeface.get();
        if (!Objects.equals(now, shownTypeface)) {
            shownTypeface = now;
            call("house_typeface", UiValue.of(now == null ? 0 : now.nativeAddress()));
        }
    }

    /** What the last {@code UiDocumentView.layout} did. */
    public UpdateStats lastUpdate() {
        return UpdateStats.read(call("last_update"));
    }

    public UiClocks clocks() {
        return clocks;
    }

    /** One frame of UI time: input timers, state machines, animations, scripts. Hosts move their other clocks before. */
    void frame(double seconds) {
        nativeUi.frame(seconds);
    }

    /** Draw providers do their GL work, before the frame's surface is begun. */
    void prepare() {
        nativeUi.prepare();
    }

    void paint(Canvas canvas, float tooltipScale) {
        nativeUi.paint(canvas, tooltipScale);
    }

    // ── lifetime ────────────────────────────────────────────────────────────

    public boolean isClosed() {
        return nativeUi.isClosed();
    }

    @Override
    public void close() {
        if (!isClosed()) {
            call("close");
            nativeUi.close();
        }
        host = null;
    }

    /** Whether the whole text is what the pattern says, or what is wrong with the pattern. */
    private static UiValue matches(UiValue v) {
        try {
            return UiValue.of(Pattern.matches(Wire.text(Wire.item(v, 0)), Wire.text(Wire.item(v, 1))));
        } catch (PatternSyntaxException e) {
            return UiValue.of(e.getMessage());
        }
    }
}
