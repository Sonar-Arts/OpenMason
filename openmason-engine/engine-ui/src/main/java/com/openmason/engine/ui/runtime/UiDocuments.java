package com.openmason.engine.ui.runtime;

import com.openmason.engine.ui.data.UiHost;
import com.openmason.engine.ui.masonry.MasonryUI;
import com.openmason.engine.ui.paint.Typeface;
import com.openmason.engine.ui.runtime.anim.UiClocks;
import com.openmason.engine.ui.script.UiScriptOptions;
import com.openmason.engine.ui.script.UiScriptRuntime;
import com.openmason.engine.ui.script.UiScriptServices;
import com.openmason.engine.ui.theme.UiTheme;
import com.openmason.engine.ui.theme.UiThemes;

import java.lang.ref.Reference;
import java.util.HashMap;
import java.util.Map;
import java.util.function.Supplier;

/**
 * Opens {@link UiDocument}s for a host and drives them: a view, its bindings and code-behind, its frame. The document
 * finds its components, sheets, pictures, fonts, scripts and graphs itself, in the content it was imported from.
 */
public final class UiDocuments {

    private UiDocuments() {
    }

    /**
     * How a document is opened.
     *
     * @param typeface      for text without a font style; asked again before every layout. May be null, and answer null
     * @param providers     the host's draw providers by id
     * @param required      refuse the document unless this host has everything it needs; null opens it anyway
     * @param hud           it runs in every frame of the game, and gets the tighter budgets for that
     * @param trustedGraphs the compiled graphs of the export are the host's own (a screen it imported itself): used
     *                      while they are current. Else graphs are compiled when the document opens
     * @param theme         how the host's own surfaces, symbols and widgets look; null: the installed themes
     */
    public record Options(Supplier<Typeface> typeface, Map<String, UiDrawProvider> providers, UiHost required,
                          boolean hud, boolean trustedGraphs, UiTheme theme) {

        public static Options of(Supplier<Typeface> typeface, Map<String, UiDrawProvider> providers) {
            return new Options(typeface, providers, null, false, false, null);
        }

        public Options requiring(UiHost host) {
            return new Options(typeface, providers, host, hud, trustedGraphs, theme);
        }

        public Options withHud(boolean on) {
            return new Options(typeface, providers, required, on, trustedGraphs, theme);
        }

        public Options withTrustedGraphs(boolean on) {
            return new Options(typeface, providers, required, hud, on, theme);
        }

        public Options withTheme(UiTheme other) {
            return new Options(typeface, providers, required, hud, trustedGraphs, other);
        }
    }

    /** @throws UiActivationException when the required host lacks something, or a shared asset is not there */
    public static UiDocumentView open(UiDocument document, Options options) {
        Map<String, Object> setup = new HashMap<>();
        setup.put("hud", options.hud());
        setup.put("trustDerived", options.trustedGraphs());
        if (options.required() != null) {
            setup.put("offer", options.required().address());
        }
        UiDocumentInstance ui;
        try {
            ui = new UiDocumentInstance(document, setup, options.typeface());
        } finally {
            Reference.reachabilityFence(options.required());
        }
        UiTheme theme = options.theme() == null ? UiThemes.installed() : options.theme();
        return new UiDocumentView(ui, new UiPainter(ui, options.providers(), theme));
    }

    /**
     * Binds {@code view} to {@code host} (when given) and runs its Lua code-behind and graphs: their converters come
     * first, then the bindings, then {@code on_open}. They close with the view.
     *
     * @param limits null: what the budgets of the document allow
     */
    public static UiScriptRuntime scripts(UiDocumentView view, UiHost host, UiScriptServices services,
                                          UiScriptOptions limits) {
        UiScriptRuntime scripts = UiScriptRuntime.load(view.instance(), limits, services);
        view.run(scripts);
        if (host != null) {
            bind(view, host);
        }
        scripts.open();
        return scripts;
    }

    /** Only the bindings, for a document that does not run its scripts. */
    public static void bind(UiDocumentView view, UiHost host) {
        view.instance().bind(host);
    }

    /**
     * One host frame: {@code uiDt} drives the {@code ui} clock and scripts, {@code gameDt} (simulation time stepped
     * this frame; 0 while the host's game is paused) the {@code game} clock.
     */
    public static void frame(UiDocumentView view, double uiDt, double gameDt) {
        if (gameDt > 0) {
            view.instance().clocks().advance(UiClocks.GAME, gameDt);
        }
        view.frame(uiDt);
    }

    /**
     * Paints {@code view} as one Masonry frame over whatever is on screen: layout, then the draw providers' GL phase
     * outside the Skia frame, then the paint inside it. {@code width}/{@code height} are the framebuffer size, in the
     * same pixel space pointer input arrives in; the pixel ratio is 1 (the UI scale is the only magnification).
     */
    public static void render(UiDocumentView view, MasonryUI masonry, int width, int height, float uiScale) {
        view.layout(width, height, uiScale, 1f);
        view.prepareProviders();
        if (!masonry.beginFrame(width, height, 1f)) {
            return;
        }
        try {
            view.paint(masonry);
        } finally {
            masonry.endFrame();
        }
    }

    /** Whether a theme can name something of its own so: {@code name} or {@code namespace:name}, not a reserved word. */
    public static boolean isThemeName(String name) {
        return NativeUi.isThemeName(name);
    }

    /** Whether the engine has a widget of that type. */
    public static boolean isBuiltIn(String widgetType) {
        return NativeUi.isBuiltIn(widgetType);
    }
}
