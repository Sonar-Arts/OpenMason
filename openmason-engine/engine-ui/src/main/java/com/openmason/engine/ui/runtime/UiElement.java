package com.openmason.engine.ui.runtime;

import com.openmason.engine.format.omui.UiNode;
import com.openmason.engine.format.omui.UiValue;
import com.openmason.engine.ui.runtime.input.EventCallbacks;
import com.openmason.engine.ui.runtime.input.UiEventHandler;
import com.openmason.engine.ui.runtime.input.UiEventType;
import com.openmason.engine.ui.runtime.style.ComputedStyle;
import com.openmason.engine.ui.runtime.widget.WidgetDescriptor;

import java.util.LinkedHashSet;
import java.util.List;
import java.util.Set;

/**
 * One element of a running document: a handle on the native runtime's. The same element is always the same object for
 * as long as somebody holds it. Reading an element that left the tree throws; {@link #isRemoved} tells.
 */
public final class UiElement {

    public static final String HOVER = "hover";
    public static final String ACTIVE = "active";
    public static final String FOCUS = "focus";
    public static final String FOCUS_VISIBLE = "focus-visible";
    public static final String DISABLED = "disabled";
    public static final String CHECKED = "checked";
    public static final String INVALID = "invalid";

    private final UiDocumentInstance owner;
    private final UiValue handle;
    private final String key;
    private final String id;
    private final String name;
    private final String type;
    private final String componentId;

    UiElement(UiDocumentInstance owner, UiValue handle) {
        this.owner = owner;
        this.handle = handle;
        UiValue about = owner.call("about", handle);
        key = Wire.text(Wire.get(about, "key"));
        id = Wire.text(Wire.get(about, "id"));
        name = Wire.text(Wire.get(about, "name"));
        type = Wire.text(Wire.get(about, "type"));
        componentId = Wire.text(Wire.get(about, "component"));
    }

    // ── identity and tree ───────────────────────────────────────────────────

    /** How native calls name this element. */
    public UiValue handle() {
        return handle;
    }

    /** Node ids joined through component instances: {@code resume/label}. */
    public String key() {
        return key;
    }

    public String id() {
        return id;
    }

    /** Null when the author gave none. */
    public String name() {
        return name.isEmpty() ? null : name;
    }

    public String type() {
        return type;
    }

    /** The component this element was authored in; null for the document's own. */
    public String componentId() {
        return componentId.isEmpty() ? null : componentId;
    }

    /** The definition it was built from. */
    public UiNode node() {
        return owner.definition(this);
    }

    public WidgetDescriptor descriptor() {
        return owner.context().widgets().get(type);
    }

    public UiDocumentInstance owner() {
        return owner;
    }

    public UiElement parent() {
        return owner.element(fact("parent"));
    }

    public List<UiElement> children() {
        return owner.elements(fact("children"));
    }

    /** Builds {@code definition} as a child at {@code index}. */
    public UiElement insertChild(int index, UiNode definition) {
        return owner.insert(this, index, definition);
    }

    public void remove() {
        if (isRemoved()) {
            throw new IllegalStateException(this + " was removed");
        }
        call("remove");
    }

    public boolean isRemoved() {
        return owner.isClosed() || !Wire.flag(call("alive"));
    }

    // ── properties ──────────────────────────────────────────────────────────

    /** Through every layer, animation on top; the widget's default when unset. */
    public UiValue prop(String property) {
        return call("prop", UiValue.of(property));
    }

    /** {@link #prop} without the animation. */
    public UiValue baseProp(String property) {
        return call("base_prop", UiValue.of(property));
    }

    /** A string property; empty for anything else. */
    public String text(String property) {
        String s = Wire.text(prop(property));
        return s == null ? "" : s;
    }

    /** Writes the local layer. False when the value does not fit or a binding owns the property. */
    public boolean setProp(String property, UiValue value) {
        return Wire.flag(write("prop", property, value));
    }

    public void clearProp(String property) {
        call("put_prop", UiValue.of("local"), UiValue.of(property));
    }

    /** What the local layer sets; null when it leaves the property alone. */
    public UiValue localProp(String property) {
        return valueOrNull(call("layer_prop", UiValue.of("local"), UiValue.of(property)));
    }

    // ── classes and states ──────────────────────────────────────────────────

    public Set<String> classes() {
        return texts("classes");
    }

    public boolean hasClass(String className) {
        return classes().contains(className);
    }

    public void addClass(String className) {
        toggleClass(className, true);
    }

    public void removeClass(String className) {
        toggleClass(className, false);
    }

    public void toggleClass(String className, boolean on) {
        write("class", className, UiValue.of(on));
    }

    /** Whether the local layer adds or removes the class; null when it leaves it alone. */
    public Boolean localClass(String className) {
        return Wire.list(call("local_targets"), Wire::text).contains("class:" + className) ? hasClass(className) : null;
    }

    public boolean hasState(String state) {
        return texts("states").contains(state) || DISABLED.equals(state) && !isEnabledInHierarchy();
    }

    public void setState(String state, boolean on) {
        call("set_state", UiValue.of(state), UiValue.of(on));
    }

    public void setEnabled(boolean enabled) {
        call("set_enabled", UiValue.of(enabled));
    }

    public boolean isEnabledInHierarchy() {
        return Wire.flag(fact("enabledInHierarchy"));
    }

    // ── style ───────────────────────────────────────────────────────────────

    /** What it shows: the cascade with animations on top. */
    public ComputedStyle computedStyle() {
        return ComputedStyle.read(call("style"));
    }

    /** The cascade alone. */
    public ComputedStyle baseStyle() {
        return ComputedStyle.read(call("base_style"));
    }

    public void setStyle(String property, UiValue value) {
        write("style", property, value);
    }

    public void clearStyle(String property) {
        call("put_style", UiValue.of("local"), UiValue.of(property));
    }

    public UiValue localStyle(String property) {
        return valueOrNull(call("layer_style", UiValue.of("local"), UiValue.of(property)));
    }

    public UiValue animatedStyle(String property) {
        return valueOrNull(call("layer_style", UiValue.of("animation"), UiValue.of(property)));
    }

    public void setAnimatedStyle(String property, UiValue value) {
        call("put_style", UiValue.of("animation"), UiValue.of(property), value);
    }

    public void clearAnimatedStyle(String property) {
        call("put_style", UiValue.of("animation"), UiValue.of(property));
    }

    public boolean isCollapsed() {
        return Wire.flag(fact("collapsed"));
    }

    public boolean isVisible() {
        return Wire.flag(fact("visible"));
    }

    // ── geometry of the last update, in device pixels ───────────────────────

    /** Where it paints and is hit. */
    public UiRect rect() {
        return Wire.rect(fact("rect"));
    }

    /** Where layout put it, before scrolling and translation. */
    public UiRect layoutRect() {
        return Wire.rect(fact("layoutRect"));
    }

    /** The area it paints after every transform. */
    public UiRect paintBounds() {
        return Wire.rect(fact("paintBounds"));
    }

    public boolean isScrollContainer() {
        return Wire.flag(fact("scrolls"));
    }

    public float scrollX() {
        return scroll(0);
    }

    public float scrollY() {
        return scroll(1);
    }

    public float maxScrollX() {
        return scroll(2);
    }

    public float maxScrollY() {
        return scroll(3);
    }

    public void scrollTo(float x, float y) {
        call("scroll_to", UiValue.of(x), UiValue.of(y));
    }

    public void scrollBy(float dx, float dy) {
        UiValue s = fact("scroll");
        scrollTo(Wire.real(Wire.item(s, 0)) + dx, Wire.real(Wire.item(s, 1)) + dy);
    }

    public void scrollIntoView() {
        call("scroll_into_view");
    }

    // ── bindings and events ─────────────────────────────────────────────────

    /** Whether a binding owns {@code target} ({@code prop:text}). */
    public boolean isBound(String target) {
        return !(call("binding_mode", UiValue.of(target)) instanceof UiValue.Null);
    }

    /** Hears events at this element and on their way back up. Handlers survive a reload that keeps the element. */
    public void on(UiEventType type, UiEventHandler handler) {
        on(type, handler, EventCallbacks.Phase.BUBBLE_UP);
    }

    public void on(UiEventType type, UiEventHandler handler, EventCallbacks.Phase phase) {
        owner.listen("listen", this, type, handler, phase);
    }

    public void off(UiEventType type, UiEventHandler handler) {
        off(type, handler, EventCallbacks.Phase.BUBBLE_UP);
    }

    public void off(UiEventType type, UiEventHandler handler, EventCallbacks.Phase phase) {
        owner.listen("unlisten", this, type, handler, phase);
    }

    // ── internals ───────────────────────────────────────────────────────────

    private UiValue call(String op, UiValue... more) {
        UiValue[] args = new UiValue[more.length + 1];
        args[0] = handle;
        System.arraycopy(more, 0, args, 1, more.length);
        return owner.call(op, args);
    }

    private UiValue write(String kind, String target, UiValue value) {
        return call("write", UiValue.of(kind), UiValue.of(target), value);
    }

    private UiValue fact(String field) {
        return call("fact", UiValue.of(field));
    }

    private float scroll(int i) {
        return Wire.real(Wire.item(fact("scroll"), i));
    }

    private Set<String> texts(String field) {
        return new LinkedHashSet<>(Wire.list(fact(field), Wire::text));
    }

    private static UiValue valueOrNull(UiValue v) {
        return v instanceof UiValue.Null ? null : v;
    }

    @Override
    public String toString() {
        return type + "[" + key + "]";
    }
}
