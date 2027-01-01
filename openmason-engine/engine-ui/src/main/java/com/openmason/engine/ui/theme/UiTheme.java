package com.openmason.engine.ui.theme;

import com.openmason.engine.ui.runtime.UiDocuments;

import java.util.Collection;
import java.util.Collections;
import java.util.LinkedHashMap;
import java.util.Map;
import java.util.SortedSet;
import java.util.TreeSet;

/**
 * What a game paints named things of its documents with (#384): {@code -sb-surface} painters,
 * {@code -sb-symbol} painters and widgets, each keyed by a namespaced name ({@code game:hotbar}). They
 * may carry bare <em>aliases</em> so documents written before the names were namespaced keep painting
 * unchanged. The engine's own entries ({@code panel}, {@code button}, {@code inset}, {@code chevron-up})
 * are native and come first: an alias cannot replace one. Immutable.
 */
public final class UiTheme {

    private final Map<String, SurfacePainter> surfaces;
    private final Map<String, String> surfaceAliases;
    private final Map<String, SymbolPainter> symbols;
    private final Map<String, String> symbolAliases;
    private final Map<String, UiThemeWidget> widgets;
    private final Map<String, String> widgetAliases;

    private UiTheme(Builder b) {
        surfaces = Collections.unmodifiableMap(new LinkedHashMap<>(b.surfaces));
        surfaceAliases = Collections.unmodifiableMap(new LinkedHashMap<>(b.surfaceAliases));
        symbols = Collections.unmodifiableMap(new LinkedHashMap<>(b.symbols));
        symbolAliases = Collections.unmodifiableMap(new LinkedHashMap<>(b.symbolAliases));
        widgets = Collections.unmodifiableMap(new LinkedHashMap<>(b.widgets));
        widgetAliases = Collections.unmodifiableMap(new LinkedHashMap<>(b.widgetAliases));
    }

    /** @return the surface named {@code name} (or aliased by it), or null */
    public SurfacePainter surface(String name) {
        return surfaces.get(surfaceAliases.getOrDefault(name, name));
    }

    /** @return the symbol named {@code name} (or aliased by it), or null */
    public SymbolPainter symbol(String name) {
        return symbols.get(symbolAliases.getOrDefault(name, name));
    }

    /** @return the game widget of {@code type}, a namespaced type or its legacy bare alias, or null */
    public UiThemeWidget widget(String type) {
        return widgets.get(canonicalType(type));
    }

    /** {@code type}, or the namespaced type it is a legacy alias of. */
    public String canonicalType(String type) {
        return widgetAliases.getOrDefault(type, type);
    }

    /** Surface names, sorted; aliases are not listed. */
    public SortedSet<String> surfaceNames() {
        return Collections.unmodifiableSortedSet(new TreeSet<>(surfaces.keySet()));
    }

    /** Symbol names, sorted; aliases are not listed. */
    public SortedSet<String> symbolNames() {
        return Collections.unmodifiableSortedSet(new TreeSet<>(symbols.keySet()));
    }

    /** Bare alias → surface name. */
    public Map<String, String> surfaceAliases() {
        return surfaceAliases;
    }

    /** Bare alias → symbol name. */
    public Map<String, String> symbolAliases() {
        return symbolAliases;
    }

    /** Legacy bare type → namespaced type. */
    public Map<String, String> widgetAliases() {
        return widgetAliases;
    }

    public Collection<UiThemeWidget> widgets() {
        return widgets.values();
    }

    /** Collects the entries of every {@link UiThemeProvider}. */
    public static final class Builder {

        private final Map<String, SurfacePainter> surfaces = new LinkedHashMap<>();
        private final Map<String, String> surfaceAliases = new LinkedHashMap<>();
        private final Map<String, SymbolPainter> symbols = new LinkedHashMap<>();
        private final Map<String, String> symbolAliases = new LinkedHashMap<>();
        private final Map<String, UiThemeWidget> widgets = new LinkedHashMap<>();
        private final Map<String, String> widgetAliases = new LinkedHashMap<>();

        Builder() {
        }

        public Builder surface(String name, SurfacePainter painter) {
            put(surfaces, name, painter, "surface");
            return this;
        }

        /** {@code -sb-surface: alias} paints {@code name}. */
        public Builder surfaceAlias(String alias, String name) {
            alias(surfaceAliases, alias, name, "surface");
            return this;
        }

        public Builder symbol(String name, SymbolPainter painter) {
            put(symbols, name, painter, "symbol");
            return this;
        }

        /** {@code -sb-symbol: alias} draws {@code name}. */
        public Builder symbolAlias(String alias, String name) {
            alias(symbolAliases, alias, name, "symbol");
            return this;
        }

        public Builder widget(UiThemeWidget widget) {
            if (widgets.putIfAbsent(widget.type(), widget) != null) {
                throw new IllegalArgumentException("widget " + widget.type() + " is already registered");
            }
            return this;
        }

        void widgetAlias(String legacy, String type) {
            if (legacy.indexOf(':') >= 0 || type.indexOf(':') < 0) {
                throw new IllegalArgumentException("a widget alias maps a bare type to a namespaced one: "
                    + legacy + " -> " + type);
            }
            if (UiDocuments.isBuiltIn(legacy)) {
                throw new IllegalArgumentException("widget alias " + legacy + " shadows a built-in type");
            }
            once(widgetAliases, legacy, type, "widget");
        }

        UiTheme build() {
            return new UiTheme(this);
        }

        private static <T> void put(Map<String, T> into, String name, T painter, String what) {
            if (!UiDocuments.isThemeName(name)) {
                throw new IllegalArgumentException("invalid theme name: " + name);
            }
            if (name.indexOf(':') < 0) {
                throw new IllegalArgumentException("a game's theme names are namespaced: " + name);
            }
            if (painter == null) {
                throw new IllegalArgumentException(what + " " + name + " has no painter");
            }
            if (into.putIfAbsent(name, painter) != null) {
                throw new IllegalArgumentException(what + " " + name + " is already registered");
            }
        }

        private static void alias(Map<String, String> aliases, String alias, String name, String what) {
            if (alias == null || alias.indexOf(':') >= 0 || !UiDocuments.isThemeName(alias)) {
                throw new IllegalArgumentException("a " + what + " alias is a bare name: " + alias);
            }
            once(aliases, alias, name, what);
        }

        private static void once(Map<String, String> aliases, String alias, String name, String what) {
            String prev = aliases.putIfAbsent(alias, name);
            if (prev != null && !prev.equals(name)) {
                throw new IllegalArgumentException(what + " alias " + alias + " already maps to " + prev);
            }
        }
    }
}
