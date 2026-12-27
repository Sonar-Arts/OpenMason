package com.openmason.engine.ui.runtime;

import com.openmason.engine.format.omui.OmuiArchive;
import com.openmason.engine.format.omui.UiDependency;
import com.openmason.engine.format.omui.UiNode;
import com.openmason.engine.format.omui.UiStyleSheet;
import com.openmason.engine.format.omui.UiValue;
import com.openmason.engine.format.omui.UiVocabulary;
import com.openmason.engine.format.omui.io.AnimationCodec;
import com.openmason.engine.format.omui.io.DocumentCodec;
import com.openmason.engine.format.omui.io.StateMachineCodec;
import com.openmason.engine.format.omui.io.StyleCodec;
import com.openmason.engine.ui.l10n.MessageCatalog;
import com.openmason.engine.ui.l10n.UiLocalizer;
import com.openmason.engine.ui.masonry.MClipboard;
import com.openmason.engine.ui.paint.Canvas;
import com.openmason.engine.ui.runtime.anim.UiAnimator;
import com.openmason.engine.ui.runtime.anim.UiClocks;
import com.openmason.engine.ui.runtime.anim.UiStateMachines;
import com.openmason.engine.ui.runtime.input.EventCallbacks;
import com.openmason.engine.ui.runtime.input.UiEvent;
import com.openmason.engine.ui.runtime.input.UiEventHandler;
import com.openmason.engine.ui.runtime.input.UiEventType;
import com.openmason.engine.ui.runtime.style.StyleTrace;
import com.openmason.engine.ui.runtime.widget.PropertyDescriptor;
import com.openmason.engine.ui.runtime.widget.WidgetDescriptor;
import com.openmason.engine.ui.theme.UiThemeWidget;
import com.openmason.engine.ui.theme.UiThemes;

import java.lang.ref.WeakReference;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.IdentityHashMap;
import java.util.LinkedHashMap;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Map;
import java.util.Objects;
import java.util.Set;
import java.util.function.Function;
import java.util.function.Predicate;
import java.util.regex.Pattern;
import java.util.regex.PatternSyntaxException;

/**
 * One running document. The runtime itself is native (OpenMason #5, docs/ui-program/ui-native.md); this is how Java
 * holds it, and where its questions about documents, sheets and Java handlers are answered. The other parts of the
 * facade (input, bindings, painting) add answers of their own with {@link #answer}. UI thread only.
 */
public final class UiDocumentInstance implements AutoCloseable {

    /** What one update did. */
    public record UpdateStats(int stylesResolved, int recordsPushed, int remeasured, int rectsChanged,
                              boolean laidOut, long nanos) {
        public static final UpdateStats NONE = new UpdateStats(0, 0, 0, 0, false, 0);
    }

    /** Element keys that survived a reload with their state, went, and came. */
    public record ReloadReport(Set<String> kept, Set<String> dropped, Set<String> added) {
    }

    @FunctionalInterface
    public interface UpdateObserver {
        void updated(UiDocumentInstance ui, UpdateStats stats);
    }

    private final UiRuntimeContext context;
    private final Map<String, Function<UiValue, UiValue>> answers = new HashMap<>();
    private final Map<Long, WeakReference<UiElement>> elements = new HashMap<>();
    private int sweepAt = 256;
    private final Map<UiEventHandler, Integer> handlerNumbers = new IdentityHashMap<>();
    private final List<UiEventHandler> handlers = new ArrayList<>();
    private final Map<OmuiArchive, Map<String, UiNode>> definitions = new IdentityHashMap<>();
    private final Map<String, UiNode> inserted = new HashMap<>();
    private final List<UpdateObserver> updateObservers = new ArrayList<>(1);
    private final NativeUi nativeUi;
    private final UiClocks clocks = new UiClocks(this);
    private final UiAnimator animator = new UiAnimator(this);
    private final UiStateMachines machines = new UiStateMachines(this);
    private OmuiArchive document;
    private UiMetrics metrics = new UiMetrics(0, 0, 1, 1);
    private UiPreferences preferences = UiPreferences.DEFAULTS;
    private UpdateStats lastUpdate = UpdateStats.NONE;
    private int textRevision = -1;

    public static UiDocumentInstance instantiate(OmuiArchive document, UiRuntimeContext context) {
        return new UiDocumentInstance(document, context);
    }

    private UiDocumentInstance(OmuiArchive document, UiRuntimeContext context) {
        this.document = Objects.requireNonNull(document, "document");
        this.context = Objects.requireNonNull(context, "context");
        UiDocumentSource source = context.source();
        answer("component", id -> document(source.component(Wire.text(id))));
        answer("stylesheet", id -> {
            UiStyleSheet sheet = source.styleSheet(Wire.text(id));
            return sheet == null ? null : StyleCodec.write(sheet);
        });
        answer("sprite_pivot", ref -> {
            double[] pivot = source.spritePivot(Wire.text(ref));
            return pivot == null ? null : Wire.array(UiValue.of(pivot[0]), UiValue.of(pivot[1]));
        });
        answer("event", this::event);
        answer("matches", UiDocumentInstance::matches);
        answer("copy", text -> {
            MClipboard.write(Wire.text(text));
            return null;
        });
        answer("paste", nothing -> {
            String text = MClipboard.read();
            return text == null ? null : UiValue.of(text);
        });
        context.measurer().attach(this);
        nativeUi = new NativeUi(Wire.object("document", document(document), "widgets", widgets(context),
            "theme", new UiValue.Arr(context.theme().stream().map(s -> (UiValue) StyleCodec.write(s)).toList()),
            "pixelGrid", UiValue.of(context.pixelGrid()),
            "hostMeasures", UiValue.of(context.measurer().measuresItself())), this::ask);
        localize();
    }

    // ── the native side ─────────────────────────────────────────────────────

    /** Runs a native operation; native/paint/src/ui_abi.cpp lists them. A closed document answers nothing. */
    public UiValue call(String op, UiValue... args) {
        return isClosed() ? UiValue.NULL : nativeUi.call(op, args);
    }

    /** Answers one of the runtime's questions (mason/ui.h). The last one to say so answers. */
    public void answer(String question, Function<UiValue, UiValue> answer) {
        answers.put(question, answer);
    }

    private UiValue ask(String question, UiValue about) {
        Function<UiValue, UiValue> a = answers.get(question);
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

    // ── document and tree ───────────────────────────────────────────────────

    public OmuiArchive document() {
        return document;
    }

    public UiRuntimeContext context() {
        return context;
    }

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

    UiElement insert(UiElement parent, int index, UiNode definition) {
        definition.flatten().forEach(n -> inserted.put(n.id(), n));
        return element(call("insert", parent.handle(), UiValue.of(index), DocumentCodec.writeNode(definition)));
    }

    UiNode definition(UiElement el) {
        OmuiArchive from = el.componentId() == null ? document : context.source().component(el.componentId());
        UiNode n = definitions.computeIfAbsent(from, a -> {
            Map<String, UiNode> byId = new HashMap<>();
            index(a.document().root(), byId);
            return byId;
        }).get(el.id());
        return n != null ? n : inserted.get(el.id());
    }

    private static void index(UiNode n, Map<String, UiNode> byId) {
        byId.putIfAbsent(n.id(), n);
        n.children().forEach(c -> index(c, byId));
        if (n.instance() != null) {
            n.instance().slots().values().forEach(slot -> slot.forEach(c -> index(c, byId)));
        }
    }

    /** Swaps in a new revision; elements whose key survives keep their state, handlers and animations. */
    public ReloadReport reload(OmuiArchive newDocument) {
        document = Objects.requireNonNull(newDocument, "document");
        definitions.clear();
        UiValue report = call("reload", document(document));
        return new ReloadReport(keys(Wire.item(report, 0)), keys(Wire.item(report, 1)), keys(Wire.item(report, 2)));
    }

    /** {@link #reload(OmuiArchive)} with the current document: picks up changed components and sheets. */
    public ReloadReport reload() {
        return reload(document);
    }

    private static Set<String> keys(UiValue v) {
        return new LinkedHashSet<>(Wire.list(v, Wire::text));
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
            return UpdateStats.NONE;
        }
        long start = System.nanoTime();
        beforeUpdate();
        return updated(call("update"), System.nanoTime() - start);
    }

    /** One host frame's layout with everything that follows it: input, lists, scripts. */
    public void layout(UiMetrics m) {
        long start = System.nanoTime();
        metrics = m;
        beforeUpdate();
        nativeUi.layout(m);
        long nanos = System.nanoTime() - start;
        lastUpdate = null; // asked for when somebody wants it
        if (!updateObservers.isEmpty()) {
            updated(call("last_update"), nanos);
        }
    }

    private void beforeUpdate() {
        context.measurer().refresh(this);
        localize();
    }

    private UpdateStats updated(UiValue stats, long nanos) {
        lastUpdate = stats(stats, nanos);
        for (int i = 0; i < updateObservers.size(); i++) {
            updateObservers.get(i).updated(this, lastUpdate);
        }
        return lastUpdate;
    }

    private static UpdateStats stats(UiValue v, long nanos) {
        return new UpdateStats(Wire.whole(Wire.item(v, 0)), Wire.whole(Wire.item(v, 1)), Wire.whole(Wire.item(v, 2)),
            Wire.whole(Wire.item(v, 3)), Wire.flag(Wire.item(v, 4)), nanos);
    }

    /** Of the last {@link #update} or {@link #layout}; without its time unless somebody observes updates. */
    public UpdateStats lastUpdate() {
        if (lastUpdate == null) {
            lastUpdate = stats(call("last_update"), 0);
        }
        return lastUpdate;
    }

    public void addUpdateObserver(UpdateObserver o) {
        updateObservers.add(Objects.requireNonNull(o, "observer"));
    }

    public void removeUpdateObserver(UpdateObserver o) {
        updateObservers.remove(o);
    }

    /** Styles only, without layout. */
    public int resolveStyles() {
        return Wire.whole(call("resolve_styles"));
    }

    /** Where the host's pointer is, in device pixels; NaN outside. {@code -sb-anchor: pointer} elements follow it. */
    public void setPointer(float x, float y) {
        if (Float.isNaN(x) || Float.isNaN(y)) {
            call("pointer");
        } else {
            call("pointer", UiValue.of(x), UiValue.of(y));
        }
    }

    /** A pointer-anchored element rides the cursor; hover tooltips stay hidden then. */
    public boolean pointerGhostShown() {
        return Wire.flag(call("ghost_shown"));
    }

    public float pixelGrid() {
        return Wire.real(call("pixel_grid"));
    }

    /** Animated positions between whole pixels, for the editor's preview. */
    public void setSubpixelAnimation(boolean on) {
        call("subpixel_animation", UiValue.of(on));
    }

    /** What has to be painted again since the last call. */
    public UiRect consumeDirtyRegion() {
        return Wire.rect(call("dirty_region"));
    }

    /** The topmost element that takes the pointer there, or null. */
    public UiElement hitTest(float x, float y) {
        return element(call("hit", UiValue.of(x), UiValue.of(y)));
    }

    /** The topmost element {@code eligible} accepts, whatever its picking mode: the designer's selection. */
    public UiElement hitDesign(float x, float y, Predicate<UiElement> eligible) {
        answer("eligible", el -> UiValue.of(eligible.test(element(el))));
        return element(call("hit_design", UiValue.of(x), UiValue.of(y)));
    }

    /** Which rules and layers styled an element. */
    public StyleTrace styleTrace(UiElement el) {
        return StyleTrace.read(call("trace", el.handle()));
    }

    // ── time and animation ──────────────────────────────────────────────────

    public UiClocks clocks() {
        return clocks;
    }

    public UiAnimator animator() {
        return animator;
    }

    public UiStateMachines stateMachines() {
        return machines;
    }

    /** One frame of UI time: input timers, state machines, animations. Hosts move their other clocks before. */
    public void frame(double seconds) {
        nativeUi.frame(seconds);
    }

    /** {@link #frame} without the input. */
    public void advanceClock(double seconds) {
        call("advance", UiValue.of(seconds));
    }

    public double clock() {
        return clocks.now(UiClocks.UI);
    }

    /** Whether something will change on its own: an animated sprite, a transition, clip or tween. */
    public boolean animating() {
        return Wire.flag(Wire.item(call("animations"), 3));
    }

    // ── painting ────────────────────────────────────────────────────────────

    /** Draw providers do their GL work, before the frame's surface is begun. */
    public void prepare() {
        nativeUi.prepare();
    }

    public void paint(Canvas canvas, float tooltipScale) {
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
    }

    // ── events for Java handlers ────────────────────────────────────────────

    void listen(String op, UiElement el, UiEventType type, UiEventHandler handler, EventCallbacks.Phase phase) {
        int number = handlerNumbers.computeIfAbsent(Objects.requireNonNull(handler, "handler"), h -> {
            handlers.add(h);
            return handlers.size();
        });
        if (!el.isRemoved()) {
            call(op, el.handle(), Wire.word(type, '-'), UiValue.of(phase == EventCallbacks.Phase.TRICKLE_DOWN),
                UiValue.of(number));
        }
    }

    private UiValue event(UiValue v) {
        UiEvent e = UiEvent.read(this, v);
        String failed = null;
        try {
            handlers.get(Wire.whole(Wire.get(v, "handler")) - 1).handle(e);
        } catch (RuntimeException problem) {
            failed = problem.toString();
        }
        return e.outcome(failed);
    }

    private static UiValue matches(UiValue v) {
        try {
            return UiValue.of(Pattern.matches(Wire.text(Wire.item(v, 0)), Wire.text(Wire.item(v, 1))));
        } catch (PatternSyntaxException e) {
            return UiValue.of(e.getMessage());
        }
    }

    // ── values ──────────────────────────────────────────────────────────────

    private void localize() {
        UiLocalizer l10n = context.localizer();
        if (l10n.revision() == textRevision) {
            return;
        }
        textRevision = l10n.revision();
        for (MessageCatalog c : l10n.catalogs()) {
            Map<String, UiValue> messages = new LinkedHashMap<>();
            c.messages().forEach((key, text) -> messages.put(key, UiValue.of(text)));
            call("catalog", UiValue.of(c.locale().toLanguageTag()), new UiValue.Obj(messages));
        }
        call("locale", UiValue.of(l10n.locale().toLanguageTag()), UiValue.of(l10n.pseudo()));
    }

    private static UiValue document(OmuiArchive a) {
        return a == null ? null : Wire.object("id", UiValue.of(a.manifest().documentId()),
            "kind", UiValue.of(a.manifest().kind().wire()), "document", DocumentCodec.write(a.document()),
            "styles", written(a.styles(), StyleCodec::write), "animations", written(a.animations(), AnimationCodec::write),
            "stateMachines", written(a.stateMachines(), StateMachineCodec::write),
            "scripts", written(a.scripts(), UiValue::of), "scriptDependencies", Wire.texts(a.dependencies().entries()
                .stream().filter(d -> d.kind() == UiDependency.Kind.SCRIPT).map(UiDependency::id).toList()),
            "graphs", Wire.texts(a.graphs().keySet()), "uiApi", UiValue.of(a.manifest().uiApi()));
    }

    private static <T> UiValue written(Map<String, T> parts, Function<T, ? extends UiValue> codec) {
        Map<String, UiValue> out = new LinkedHashMap<>();
        parts.forEach((id, part) -> out.put(id, codec.apply(part)));
        return new UiValue.Obj(out);
    }

    private static UiValue widgets(UiRuntimeContext context) {
        List<UiValue> out = new ArrayList<>();
        for (WidgetDescriptor d : context.widgets().all()) {
            List<UiValue> properties = new ArrayList<>();
            for (PropertyDescriptor p : d.properties().values()) {
                properties.add(Wire.object("name", UiValue.of(p.name()), "type", UiValue.of(p.type().wire()),
                    "default", p.defaultValue(), "keywords", Wire.texts(p.keywords())));
            }
            UiThemeWidget themed = UiThemes.installed().widget(d.type());
            out.add(Wire.object("type", UiValue.of(d.type()), "version", UiValue.of(d.version()),
                "acceptsChildren", UiValue.of(d.acceptsChildren()), "measured", UiValue.of(d.measured()),
                "properties", new UiValue.Arr(properties),
                "role", UiValue.of(themed == null ? "none" : themed.accessibleRole()))); // the built-in types' are native
        }
        Map<String, UiValue> aliases = new LinkedHashMap<>();
        UiVocabulary.widgetAliases().forEach((bare, type) -> aliases.put(bare, UiValue.of(type)));
        return Wire.object("widgets", new UiValue.Arr(out), "aliases", new UiValue.Obj(aliases));
    }
}
