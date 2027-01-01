package com.openmason.engine.ui.runtime;

import com.openmason.engine.ui.data.UiValue;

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

    /** The name scripts and selectors use, or null. */
    public String name() {
        return name.isEmpty() ? null : name;
    }

    public String type() {
        return type;
    }

    /** The component that defines it; null for an element of the document itself. */
    public String componentId() {
        return componentId.isEmpty() ? null : componentId;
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

    public boolean isRemoved() {
        return owner.isClosed() || !Wire.flag(call("alive"));
    }

    // ── properties, classes, states ─────────────────────────────────────────

    /** The value it shows now: animation, script, binding, document, then the widget's default. */
    public UiValue prop(String property) {
        return call("prop", UiValue.of(property));
    }

    /** A string property; empty when it has none. */
    public String text(String property) {
        String s = Wire.text(prop(property));
        return s == null ? "" : s;
    }

    /** Whether the document binds {@code prop:<name>}, {@code style:<name>} or {@code class:<name>}. */
    public boolean isBound(String target) {
        return !(call("binding_mode", UiValue.of(target)) instanceof UiValue.Null);
    }

    public Set<String> classes() {
        return texts("classes");
    }

    public boolean hasClass(String className) {
        return classes().contains(className);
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

    // ── style and place ─────────────────────────────────────────────────────

    /** A computed style value, or a custom property ({@code --accent}); {@link UiValue#NULL} when nothing sets it. */
    public UiValue style(String property) {
        return Wire.get(Wire.get(call("style"), property.startsWith("--") ? "customs" : "values"), property);
    }

    /** {@code display: none}, its own or an ancestor's. */
    public boolean isCollapsed() {
        return Wire.flag(fact("collapsed"));
    }

    public boolean isVisible() {
        return Wire.flag(fact("visible"));
    }

    /** Where it is, in device pixels, with scrolling and translation. */
    public UiRect rect() {
        return Wire.rect(fact("rect"));
    }

    /** Where layout put it, before scrolling and translation. */
    public UiRect layoutRect() {
        return Wire.rect(fact("layoutRect"));
    }

    private UiValue call(String op, UiValue... more) {
        UiValue[] args = new UiValue[more.length + 1];
        args[0] = handle;
        System.arraycopy(more, 0, args, 1, more.length);
        return owner.call(op, args);
    }

    private UiValue fact(String field) {
        return call("fact", UiValue.of(field));
    }

    private Set<String> texts(String field) {
        return new LinkedHashSet<>(Wire.list(fact(field), Wire::text));
    }

    @Override
    public String toString() {
        return type + "[" + key + "]";
    }
}
