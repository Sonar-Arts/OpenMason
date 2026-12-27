package com.openmason.engine.ui.runtime.paint;

import com.openmason.engine.format.omui.OmuiArchive;
import com.openmason.engine.format.omui.UiDocument;
import com.openmason.engine.format.omui.UiStyleSheet;
import com.openmason.engine.ui.masonry.MKeys;
import com.openmason.engine.ui.runtime.UiCanvasCommands;
import com.openmason.engine.ui.runtime.UiDocs.N;
import com.openmason.engine.ui.runtime.UiDocumentInstance;
import com.openmason.engine.ui.runtime.UiElement;
import com.openmason.engine.ui.runtime.input.CompositionEvent;
import com.openmason.engine.ui.runtime.input.UiInputRouter;

import java.util.*;
import java.util.function.BiConsumer;

import static com.openmason.engine.ui.runtime.UiDocs.*;

/** The documents of the painting goldens: hand-picked ones and seeded random ones. */
final class PaintGoldenScenes {

    /** {@code act} runs once per frame after a first layout: it may use the router and the elements. */
    static final class Scene {
        final String name;
        final OmuiArchive doc;
        int w;
        int h;
        float scale = 1;
        int backdrop = 0xFF405060;
        boolean reducedMotion;
        float textScale = 1;
        float tooltipScale = 1;
        float grid = 1;
        double[] clocks = {0};
        BiConsumer<Integer, UiDocumentView> act = (frame, view) -> { };
        final Map<String, OmuiArchive> components = new LinkedHashMap<>();
        final Map<String, Commands> canvases = new LinkedHashMap<>();

        Scene(String name, OmuiArchive doc, int w, int h) {
            this.name = name;
            this.doc = doc;
            this.w = w;
            this.h = h;
        }

        Scene scale(float s) {
            scale = s;
            return this;
        }

        /** The same content, all of it, at another scale. */
        Scene zoomed(float s) {
            w = (int) Math.ceil(w * s);
            h = (int) Math.ceil(h * s);
            return scale(s);
        }

        Scene act(BiConsumer<Integer, UiDocumentView> a) {
            act = a;
            return this;
        }

        Scene clocks(double... c) {
            clocks = c;
            return this;
        }
    }

    record Commands(float[] floats, String[] strings, String[] textures) implements UiCanvasCommands {
        @Override
        public int size() {
            return floats.length;
        }

        @Override
        public float get(int i) {
            return floats[i];
        }

        @Override
        public String string(int id) {
            return id < 0 || id >= strings.length ? null : strings[id];
        }

        @Override
        public String texture(int id) {
            return id < 0 || id >= textures.length ? null : textures[id];
        }
    }

    private static N root(N... kids) {
        return box("root").style("width", "100%").style("height", "100%").style("flex-direction", "row").style("flex-wrap", "wrap")
            .style("align-items", "flex-start").style("align-content", "flex-start").style("row-gap", 6).style("column-gap", 6)
            .style("padding-left", 6).style("padding-top", 6).kids(kids);
    }

    private static N cell(String id, String type, double w, double h, Object... style) {
        N n = node(id, type).style("width", w).style("height", h);
        for (int i = 0; i < style.length; i += 2) {
            n.style((String) style[i], style[i + 1]);
        }
        return n;
    }

    private static Scene scene(String name, int w, int h, N root) {
        return new Scene(name, screen("t:ui/" + name, root), w, h);
    }

    static void state(UiDocumentView v, String key, String... states) {
        for (String s : states) {
            v.instance().find(key).setState(s, true);
        }
    }

    static List<Scene> curated() {
        List<Scene> out = new ArrayList<>();
        for (float scale : new float[]{1, 1.5f, 0.75f}) {
            String x = "x" + scale;
            out.add(widgets("widgets-" + x).zoomed(scale));
            out.add(boxes("boxes-" + x).zoomed(scale));
            out.add(text("text-" + x).zoomed(scale));
            out.add(sprites("sprites-" + x).zoomed(scale));
            out.add(fields("fields-" + x).zoomed(scale));
        }
        out.add(symbols());
        out.add(layers(false));
        out.add(layers(true));
        out.add(exactGrid());
        out.add(animated());
        out.add(images("nearest").scale(1.25f));
        out.add(images("linear").scale(1.25f));
        out.add(images("nearest-raw").scale(1.25f));
        out.add(canvas().scale(1.3f));
        Scene still = animatedNamed("animated-still");
        still.reducedMotion = true;
        out.add(still);
        out.add(restarts());
        out.add(hosted());
        out.add(component());
        Scene big = text("text-player-scale");
        big.textScale = 1.3f;
        big.backdrop = 0;
        out.add(big);
        out.add(tooltip(false, 1));
        out.add(tooltip(true, 1.5f));
        out.add(scrolls().scale(1.25f));
        out.add(new Scene("pause-menu", UiVisualFixtureTest.menu(), 480, 400));
        return out;
    }

    private static Scene widgets(String name) {
        N r = root();
        for (String s : new String[]{"plain", "hover", "active", "focus-visible", "disabled", "invalid"}) {
            r.kids(cell("button-" + s, "Button", 60, 26, "justify-content", "center").kids(label("caption-" + s, s).style("text-align", "center")));
        }
        for (String s : new String[]{"none", "success", "error", "warning", "info", "busy"}) {
            r.kids(cell("status-" + s, s.equals("busy") ? "Box" : "Button", 50, 24).prop("status", s));
        }
        r.kids(cell("ring", "Box", 40, 20, "background-color", "#304050", "border-radius", 5));
        r.kids(cell("styled", "Button", 50, 24, "background-color", "#20406080"));
        r.kids(cell("surfaced", "Button", 50, 24, "-sb-surface", "none"));
        for (String s : new String[]{"panel", "inset", "button", "button-hover", "button-disabled", "stripes", "t:stripes", "t:nothing"}) {
            r.kids(cell("surface-" + s.replace(':', '-'), "Box", 46, 34, "-sb-surface", s));
        }
        r.kids(cell("tiny", "Button", 2, 20), cell("flat", "Box", 30, 1, "-sb-surface", "panel"));
        r.kids(cell("tinted", "Button", 50, 24, "-sb-tint", "#FF8080C0").kids(label("tinted-text", "not tinted")));
        return scene(name, 330, 280, r).act((f, v) -> {
            state(v, "button-hover", "hover");
            state(v, "button-active", "active");
            state(v, "button-focus-visible", "focus", "focus-visible");
            state(v, "button-invalid", "invalid");
            state(v, "ring", "focus-visible");
            v.instance().find("button-disabled").setEnabled(false);
        });
    }

    private static Scene boxes(String name) {
        N r = root();
        int i = 0;
        for (Object[] s : new Object[][]{
            {"background-color", "#C04040"}, {"background-color", "#C0404080", "border-radius", 8},
            {"border-color", "#FFFFFF", "bl", 1, "bt", 1, "br", 1, "bb", 1}, {"border-color", "#FFFFFF80", "bl", 3, "bt", 3, "br", 3, "bb", 3, "border-radius", 9, "background-color", "#204060"},
            {"border-color", "#FFFF00", "bl", 1, "bt", 2, "br", 3, "bb", "4dpx"}, {"border-color", "#00FF00", "bt", 2, "border-radius", 5},
            {"border-color", "#FFFFFF", "bl", 2, "bt", 2, "br", 2, "bb", 2, "-sb-border-align", "center", "border-radius", 3},
            {"border-color", "#FF00FF"}, {"background-color", "#40C040", "-sb-shadow-color", "#000000A0", "-sb-shadow-offset-x", 3, "-sb-shadow-offset-y", "4dpx", "-sb-shadow-blur", 1.5},
            {"background-color", "#4040C0", "-sb-shadow-color", "#FF0000", "border-radius", 6, "-sb-shadow-offset-x", -2},
            {"background-color", "#A0A0A0", "-sb-tint", "#80C0FF80"}, {"background-color", "#A0A0A0", "opacity", 0.35},
            {"background-color", "#A0A060", "rotate", 20}, {"background-color", "#60A0A0", "scale", 0.6, "border-radius", 4}, {"background-color", "#A060A0", "rotate", -33, "scale", 1.2, "transform-origin-x", 0, "transform-origin-y", "100%"},
            {"background-color", "#777777", "opacity", 0}, {"background-color", "#777777", "visibility", "hidden"}, {"-sb-symbol", "gear", "color", "#FFD040", "-sb-shadow-color", "#00000080", "-sb-shadow-offset-y", 2},
            {"-sb-symbol", "star", "-sb-text-effect", "none", "-sb-tint", "#FF000080", "opacity", 0.8}, {"-sb-symbol", "t:dot", "color", "#30FF30"}, {"-sb-symbol", "t:dot", "-sb-text-effect", "none"}, {"-sb-symbol", "nope"}, {"-sb-symbol", "auto"}}) {
            N n = cell("b" + i, "Box", 34, 26);
            for (int k = 0; k < s.length; k += 2) {
                String p = (String) s[k];
                n.style(switch (p) {
                    case "bl" -> "border-left-width";
                    case "bt" -> "border-top-width";
                    case "br" -> "border-right-width";
                    case "bb" -> "border-bottom-width";
                    default -> p;
                }, s[k + 1]);
            }
            n.kids(cell("kid" + i++, "Box", 12, 40, "background-color", "#FFFFFF40"));
            r.kids(n);
        }
        r.kids(cell("clip", "Box", 30.4, 26.7, "overflow", "hidden", "-sb-clip", "antialias", "translate-x", 0.4, "background-color", "#101010").kids(cell("over", "Box", 60, 60, "background-color", "#E0E020")));
        r.kids(cell("hard", "Box", 30.4, 26.7, "overflow", "hidden", "rotate", 10).kids(cell("over2", "Box", 60, 60, "background-color", "#E020E0")));
        return scene(name, 330, 200, r);
    }

    private static Scene text(String name) {
        N r = root();
        int i = 0;
        for (Object[] t : new Object[][]{
            {"Plain label"}, {"left", "width", 90}, {"center", "width", 90, "text-align", "center"}, {"right", "width", 90, "text-align", "right"},
            {"None", "-sb-text-effect", "none"}, {"TITLE", "-sb-text-effect", "title", "color", "#FFDC64", "font-size", 26}, {"Faded title", "-sb-text-effect", "title", "color", "#FFDC6480"},
            {"Shade", "-sb-text-shadow-color", "#FF000080"}, {"Half", "color", "#FFFFFF80"}, {"Gone", "color", "#FFFFFF00"}, {"Gone shade", "color", "#FFFFFF00", "-sb-text-shadow-color", "#00FF00"},
            {"dash \u2014 \u201Cquote\u201D \u2026 5\u00B0 \u2192 \u00D7\u200B"}, {"emoji \uD83D\uDE00 kept", "width", 120, "text-align", "right"}, {"tall", "height", 40, "background-color", "#20202080"},
            {"base", "height", 30, "-sb-baseline", 9, "background-color", "#20202080"}, {"percent", "height", 30, "-sb-baseline", "50%", "background-color", "#20202080"},
            {"dpx", "font-size", "11dpx"}, {"mono \u2014 \u00E9\u4E00", "font", "t:mono", "font-size", 13}, {"no such font", "font", "t:nothing", "font-size", 9.3},
            {"The quick brown fox jumps over the lazy dog", "white-space", "normal", "width", 110, "font-size", 14},
            {"centred words that wrap here", "white-space", "normal", "width", 90, "text-align", "center", "line-height", 22, "font-size", 14, "height", 90, "background-color", "#20202080"},
            {"right words that wrap here", "white-space", "normal", "width", 90, "text-align", "right", "font-size", 14, "-sb-max-lines", 2, "text-overflow", "ellipsis"},
            {"cut off at the edge", "width", 70, "text-overflow", "ellipsis", "font-size", 15}, {"  pre  \n wrapped\ttab\n\nend", "white-space", "pre-wrap", "width", 80, "font-size", 13},
            {"Incomprehensibilities\uD83D\uDC68\u200D\uD83D\uDC69\u200D\uD83D\uDC67e\u0301", "white-space", "normal", "width", 60, "font-size", 14}, {"one\ntwo", "font-size", 12}, {""}}) {
            N n = label("t" + i++, (String) t[0]);
            for (int k = 1; k < t.length; k += 2) {
                n.style((String) t[k], t[k + 1]);
            }
            r.kids(n);
        }
        r.kids(label("rich", "[b]Bold[/b] [i]slanted[/i] [u]under line[/u] [color=#FF8080]red [color=#80FF8080]half [b]green[/b][/color] red[/color] \\[b] [x] [/b]").prop("rich", true)
            .style("width", 150).style("white-space", "normal").style("font-size", 15).style("color", "#FFFFFFC0"));
        r.kids(label("rich-line", "[COLOR=#+12345]a[/Color][u] [/u][u]b[/u]c").prop("rich", true).style("-sb-text-effect", "title"));
        r.kids(label("rich-mono", "x[b]y[i]z[/i][/b]").prop("rich", true).style("font", "t:mono").style("-sb-text-effect", "none"));
        r.kids(box("baseline").style("flex-direction", "row").style("align-items", "baseline").kids(label("b1", "Base").style("font-size", 12),
            label("b2", "Line").style("font-size", 28), node("b3", "TextField").prop("text", "field"), label("b4", "a b").style("white-space", "normal").style("line-height", 30)));
        return scene(name, 420, 470, r);
    }

    private static Scene sprites(String name) {
        N r = root();
        int i = 0;
        for (String ref : new String[]{"t:checker", "t:frame#nine", "t:frame#nine-tile", "t:frame#nine-hollow", "t:frame#nine-linear", "t:frame#nine-bad", "t:atlas#region",
            "t:atlas#tile", "t:atlas#tile-linear", "t:atlas#whole-pixels", "t:atlas#loop", "t:skin", "t:nothing", "none"}) {
            r.kids(cell("bg" + i, "Box", 47, 33, "background-image", ref), node("img" + i++, "Image").prop("source", ref));
        }
        r.kids(cell("small", "Box", 5, 4, "background-image", "t:frame#nine"), cell("narrow", "Image", 6, 30).prop("source", "t:frame#nine-tile"),
            cell("under", "Image", 5, 4).prop("source", "t:atlas#whole-pixels"));
        r.kids(cell("lone", "Image", 40, 30, "opacity", 0.4, "-sb-tint", "#FF80FFC0").prop("source", "t:frame#nine-linear"));
        r.kids(cell("not-lone", "Image", 40, 30, "opacity", 0.4, "-sb-tint", "#FF80FFC0", "background-color", "#20202080").prop("source", "t:frame#nine-tile"));
        r.kids(cell("shadowed", "Image", 30, 30, "-sb-shadow-color", "#000000", "-sb-shadow-offset-x", 3, "-sb-shadow-offset-y", 3, "-sb-shadow-blur", 2).prop("source", "t:frame#nine"));
        r.kids(cell("shadowed-box", "Image", 30, 30, "background-color", "#FF8000", "-sb-shadow-color", "#0000FF80", "-sb-shadow-offset-x", 3).prop("source", "t:frame#nine-hollow"));
        for (String s : new String[]{"hover", "active", "disabled", "focus-visible"}) {
            r.kids(cell("skin-" + s, "Button", 40, 30, "background-image", "t:skin"));
        }
        return scene(name, 330, 330, r).act((f, v) -> {
            state(v, "skin-hover", "hover");
            state(v, "skin-active", "hover", "active");
            state(v, "skin-focus-visible", "focus-visible");
            v.instance().find("skin-disabled").setEnabled(false);
        });
    }

    /** Every fill mode against sizes that put texel edges on pixel centres. */
    private static Scene images(String sampling) {
        N r = root();
        for (String mode : new String[]{"stretch", "integer", "tile", "nine-slice"}) {
            for (double[] s : new double[][]{{18, 18}, {34.5, 23}, {9.6, 40}}) {
                for (String ref : new String[]{"t:checker", "t:frame#nine-tile"}) {
                    r.kids(cell("i" + mode + s[0] + ref.length(), "Box", s[0], s[1], "background-image", ref, "-sb-image-scale", mode, "-sb-sampling", sampling));
                }
            }
        }
        r.kids(cell("turned", "Image", 30, 30, "-sb-sampling", sampling, "rotate", 17).prop("source", "t:frame#nine"));
        return scene("images-" + sampling, 300, 240, r);
    }

    private static Scene fields(String name) {
        N r = root(
            cell("empty", "TextField", 90, 28).prop("placeholder", "Search\u2026"), cell("plain", "TextField", 90, 28).prop("text", "Hello world"),
            cell("secret", "TextField", 90, 28).prop("text", "pa\uD83D\uDE00s\u0301s").prop("password", true),
            cell("caret", "TextField", 90, 28).prop("text", "a long value that scrolls away"), cell("chosen", "TextField", 90, 28).prop("text", "select me"),
            cell("lines", "TextField", 110, 62).prop("text", "first line\n\nthird one").prop("multiline", true),
            cell("compose", "TextField", 110, 28).prop("text", "ab cd"), cell("secret-compose", "TextField", 110, 28).prop("text", "abcd").prop("password", true),
            cell("legacy", "TextField", 110, 28, "-sb-caret", "underscore", "-sb-baseline", 19, "background-color", "#101820", "color", "#80FF80").prop("text", "World 1"),
            cell("off", "TextField", 90, 28, "padding-left", 3).prop("text", "disabled"), cell("bad", "TextField", 90, 28).prop("text", "x"),
            cell("mono", "TextField", 110, 28, "font", "t:mono", "font-size", 12, "border-radius", 4, "-sb-border-align", "center", "border-color", "#8080FF").prop("text", "mono \u2014 text").prop("status", "success"),
            node("natural", "TextField").prop("text", "two\nlines").prop("multiline", true), node("natural-empty", "TextField").prop("placeholder", "hint"));
        return scene(name, 340, 290, r).clocks(0, 0, 0, 0, 0, 0, 0, 0).act((frame, v) -> {
            UiInputRouter in = v.input();
            UiDocumentInstance ui = v.instance();
            ui.find("off").setEnabled(false);
            state(v, "bad", "invalid");
            switch (frame) {
                case 0 -> v.focus(ui.find("caret"));
                case 1 -> {
                    for (int i = 0; i < 18; i++) {
                        in.key(MKeys.KEY_LEFT, MKeys.PRESS, 0);
                    }
                }
                case 2 -> {
                    v.focus(ui.find("chosen"));
                    in.key(MKeys.KEY_LEFT, MKeys.PRESS, MKeys.MOD_SHIFT | MKeys.MOD_CONTROL);
                }
                case 3 -> {
                    v.focus(ui.find("lines"));
                    in.key(MKeys.KEY_A, MKeys.PRESS, MKeys.MOD_CONTROL);
                    in.key(MKeys.KEY_UP, MKeys.PRESS, MKeys.MOD_SHIFT);
                }
                case 4 -> {
                    v.focus(ui.find("compose"));
                    in.key(MKeys.KEY_LEFT, MKeys.PRESS, 0);
                    in.composition(CompositionEvent.Phase.START, "", 0);
                    in.composition(CompositionEvent.Phase.UPDATE, "n\u00EDh", 2);
                }
                case 5 -> {
                    in.composition(CompositionEvent.Phase.CANCEL, "", 0);
                    v.focus(ui.find("secret-compose"));
                    in.key(MKeys.KEY_LEFT, MKeys.PRESS, 0);
                    in.composition(CompositionEvent.Phase.START, "", 0);
                    in.composition(CompositionEvent.Phase.UPDATE, "e\u0301x", 1);
                }
                case 6 -> {
                    in.composition(CompositionEvent.Phase.CANCEL, "", 0);
                    v.focus(ui.find("legacy"));
                }
                default -> {
                    v.focus(ui.find("empty"));
                    in.tick(0.7); // the caret is in its dark half
                }
            }
        });
    }

    private static Scene symbols() {
        N r = root();
        for (com.openmason.engine.ui.masonry.MSymbol m : com.openmason.engine.ui.masonry.MSymbol.values()) {
            String name = m.name().toLowerCase(Locale.ROOT).replace('_', '-');
            for (double size : new double[]{9, 24, 41}) {
                r.kids(cell(name + size, "Box", size + (size == 41 ? 10 : 0), size, "-sb-symbol", name, "color", "#F0E0B0D0", "-sb-text-effect", size == 24 ? "none" : "shadow"));
            }
        }
        return scene("symbols", 420, 270, r);
    }

    private static Scene layers(boolean turned) {
        N panel = cell("panel", "Box", 120, 80, "background-color", "#305070", "opacity", 0.8, "overflow", "hidden");
        if (turned) {
            panel.style("rotate", 12).style("scale", 1.1);
        }
        panel.kids(cell("popup", "Box", 70, 30, "position", "absolute", "left", 80, "top", 60, "-sb-layer", 2, "background-color", "#C0C040", "rotate", turned ? 5 : 0),
            cell("low", "Box", 60, 30, "position", "absolute", "left", 90, "top", 50, "-sb-layer", -1, "background-color", "#40C0C0"),
            cell("clipped", "Box", 90, 20, "position", "absolute", "left", 60, "top", 10, "background-color", "#C04040"));
        N ghost = cell("ghost", "Box", 24, 24, "position", "absolute", "left", 4, "top", 6, "-sb-anchor", "pointer", "-sb-surface", "panel", "opacity", 0.9)
            .kids(cell("carried", "Image", 16, 16).prop("source", "t:checker"));
        return scene(turned ? "layers-turned" : "layers", 240, 180, root(panel.style("left", 30).style("top", 30), ghost)).act((f, v) -> v.pointerMove(100, 70));
    }

    private static Scene scrolls() {
        N view = cell("view", "ScrollView", 100, 80, "background-color", "#202020").prop("horizontal", true);
        N wide = cell("wide", "Box", 180, 200, "flex-shrink", 0).style("background-image", "t:atlas#tile");
        view.kids(wide);
        N hidden = cell("hidden", "Box", 60, 60, "overflow", "scroll", "-sb-clip", "antialias", "background-color", "#602020");
        hidden.kids(cell("tall", "Box", 20, 190, "flex-shrink", 0, "background-color", "#C0C0C0"));
        return scene("scrolls", 260, 160, root(view, hidden)).act((f, v) -> {
            v.instance().find("view").scrollTo(37, 60);
            v.instance().find("hidden").scrollTo(0, 25);
        });
    }

    private static Scene exactGrid() {
        N r = root().style("-sb-pixel-grid", "none").style("-sb-font-grid", "none");
        for (double size : new double[]{11, 13.3, 15, 17.7}) {
            r.kids(label("s" + size, "Exact " + size).style("font-size", size).style("translate-x", 0.3));
            r.kids(label("w" + size, "wraps at spaces").style("font-size", size).style("white-space", "normal").style("width", 61.3));
        }
        r.kids(cell("b", "Box", 20.3, 11.7, "background-color", "#C04040"), cell("n", "Box", 40.3, 31.7, "background-image", "t:frame#nine-tile"), cell("f", "TextField", 70.2, 21.1).prop("text", "off grid"));
        return scene("exact-grid", 330, 170, r).scale(1.25f);
    }

    private static Scene animated() {
        return animatedNamed("animated");
    }

    private static Scene animatedNamed(String name) {
        N r = root();
        for (String s : new String[]{"loop", "ping", "once"}) {
            r.kids(cell(s, "Image", 32, 32).prop("source", "t:atlas#" + s), cell("bg-" + s, "Box", 32, 32, "background-image", "t:atlas#" + s, "rotate", 8));
        }
        return scene(name, 240, 100, r).clocks(0.05, 0.16, 0.34, 0.49, 0.71, 3.2, 0.02).act((f, v) -> {
            if (f == 3) {
                v.instance().find("once").setStyle("display", value("none"));
            }
        });
    }

    /** A play-once sprite starts again when its element shows another one, and when the clock goes back. */
    private static Scene restarts() {
        N flash = cell("flash", "Box", 40, 40).cls("flash");
        OmuiArchive doc = screen("t:ui/restarts", root(flash, cell("same", "Image", 40, 40).prop("source", "t:atlas#once")),
            sheet("s", rule(".flash", "background-image", "t:atlas#once"), rule(".flash:hover", "background-image", "t:atlas#once-more")));
        return new Scene("restarts", doc, 110, 60).clocks(0, 0.31, 0.34, 0.45, 0.5, 0.62, 0.3, 0.42).act((f, v) -> v.instance().find("flash").setState("hover", f == 2 || f == 3));
    }

    private static Scene hosted() {
        N clip = cell("clip", "Box", 40, 30, "overflow", "hidden").kids(cell("away", "DrawProvider", 30, 30, "position", "absolute", "left", 60).prop("provider", "t:missing-too"),
            cell("partly", "DrawProvider", 40, 40, "position", "absolute", "left", 20).prop("provider", "t:box"));
        return scene("hosted", 300, 150, root(
            cell("box", "DrawProvider", 40, 30).prop("provider", "t:box"), cell("missing", "DrawProvider", 40, 30).prop("provider", "t:missing"),
            cell("fail", "DrawProvider", 40, 30).prop("provider", "t:fail"), cell("none", "DrawProvider", 40, 30), cell("small", "DrawProvider", 7, 6).prop("provider", "t:missing"),
            cell("slot", "t:Slot", 36, 36).prop("provider", "t:box"), cell("alias", "GoldenSlot", 36, 36).prop("provider", "t:missing"), cell("bare", "t:Slot", 36, 36),
            cell("turned", "t:Slot", 36, 36, "rotate", 15, "opacity", 0.6, "-sb-tint", "#FFC0C0").prop("provider", "t:box"),
            cell("faded", "DrawProvider", 36, 36, "opacity", 0).prop("provider", "t:box"), clip)).clocks(0, 0);
    }

    private static Scene component() {
        OmuiArchive part = com.openmason.engine.ui.runtime.UiDocs.component("t:part", cell("shell", "Box", 40, 40, "background-color", "#303030").kids(
            cell("own", "Image", 30, 30).prop("source", "t:shared")), contract(List.of(), List.of()));
        Scene s = scene("component", 200, 80, root(cell("mine", "Image", 30, 30).prop("source", "t:shared"), inst("part", "t:part", Map.of()), inst("again", "t:part", Map.of())));
        s.components.put("t:part", part);
        return s;
    }

    private static Scene tooltip(boolean focus, float scale) {
        N a = cell("a", "Button", 60, 24).prop("tooltip", "A tooltip \u2014 with a dash").prop("focusable", true);
        N b = cell("b", "Button", 60, 24, "position", "absolute", "left", 170, "top", 90).prop("tooltip", "Kept on the screen").prop("focusable", true);
        N r = root(a, b);
        if (!focus) {
            r.style("-sb-tooltip-offset", "9dpx");
        }
        Scene s = scene("tooltip-" + (focus ? "focus" : "pointer"), 320, 160, r).scale(scale).clocks(0, 0).act((f, v) -> {
            UiElement e = v.instance().find(f == 0 ? "a" : "b");
            if (focus) {
                v.input().focus().focus(e, com.openmason.engine.ui.runtime.input.InputDevice.KEYBOARD);
            } else {
                v.pointerMove(e.rect().x() + 10.3f, e.rect().y() + 9.6f);
                v.input().tick(1);
            }
        });
        s.tooltipScale = scale;
        return s;
    }

    private static Scene canvas() {
        List<Float> c = new ArrayList<>();
        add(c, 2, 2, 2, 20, 12, 0xFF8040, 0.8, 3, 40, 14, 9.5, 0x40FF80, 1, 4, 2, 30, 60, 41.5, 2.5, 0x8080FF, 0.7);
        add(c, 5, 0, 70, 4, 24, 24, 0, 0, -1, -1, 1, 5, 1, 100, 4, 24, 24, 2, 2, 5, 40, 0.5, 5, 2, 130, 4, 20, 20, 0, 0, -1, -1, 2, 5, 9, 0, 0, 10, 10, 0, 0, -1, -1, 1);
        add(c, 6, 0, 4, 60, 14, 0xFFFFFF, 1, 6, 1, 4, 74, 10, 0xFFFF00, 0.5, 6, 7, 0, 0, 10, 0, 1);
        double[] numbers = {0, 0.125, -0.125, 2.5, -2.5, 1234567.9, 0.045, 1e-7, 99.995, 16777216, -0.0004};
        for (int i = 0; i < numbers.length; i++) {
            add(c, 7, numbers[i], 4 + i % 4 * 45, 88 + i / 4 * 12, 9, 0xFFFFFF, 1, i % 4);
        }
        add(c, 8, 90, 40, 30, 20, 10, 5, 5, 2, 80, 30, 60, 60, 0x202020, 1, 8, 95, 45, 10, 40, 3, 100, 50, 12, 0xFF0000, 1, 9, 3, 110, 50, 6, 0x00FF00, 1, 9, 9, 11, 2, 150, 60, 8, 8, 0xFFFFFF, 1);
        add(c, 99, 2, 0, 0, 200, 200, 0, 1);
        float[] f = new float[c.size()];
        for (int i = 0; i < f.length; i++) {
            f[i] = c.get(i);
        }
        Scene s = scene("canvas", 260, 200, root(cell("c", "Canvas", 185, 125, "background-color", "#404040", "rotate", 3), cell("cut", "Canvas", 20, 20), cell("unset", "Canvas", 20, 20)))
            .clocks(0.12, 0.31);
        s.canvases.put("c", new Commands(f, new String[]{"Score \u2014 \u00D7", "two"}, new String[]{"t:checker", "t:frame#nine", "t:atlas#ping"}));
        s.canvases.put("cut", new Commands(new float[]{2, 1, 1, 8, 8, 0xFF, 1, 2, 1, 1, 18}, new String[0], new String[0]));
        return s;
    }

    private static void add(List<Float> c, double... v) {
        for (double d : v) {
            c.add((float) d);
        }
    }

    // ── random ──────────────────────────────────────────────────────────────

    private static final String[] COLORS = {"#FF4020", "#30A060C0", "#4060FF80", "#FFFFFF", "#10101080", "#FFDC64"};
    private static final String[] IMAGES = {"t:checker", "t:frame", "t:atlas", "t:frame#nine", "t:frame#nine-tile", "t:frame#nine-hollow", "t:frame#nine-linear", "t:frame#nine-bad", "t:atlas#region",
        "t:atlas#tile", "t:atlas#tile-linear", "t:atlas#whole-pixels", "t:atlas#loop", "t:atlas#ping", "t:atlas#once", "t:skin", "none", "t:nothing"};
    private static final String[] TEXTS = {"Stone", "A longer label with words", "x", "", "dash \u2014 \u2018q\u2019 \u2264 \u00B5", "\uD83D\uDE00 smile", "line\nbreak", "  spaced   out ", "e\u0301\u0302xtraordinarily", "\u4E00\u4E8C \u00FC\u00DF",
        "[b]rich[/b] [color=#FF0000]text[/color] [u]here[/u]", "tab\tand\r\nreturn", "10 \u00D7 20 \u2192 200\u2026"};

    static Scene random(int seed) {
        Random r = new Random(seed * 7919L + 13);
        int[] ids = {0};
        N root = tree(r, ids, 0).style("width", "100%").style("height", "100%").style("display", "flex").style("visibility", "visible").style("opacity", 1).style("scale", 1);
        if (r.nextInt(6) == 0) {
            root.style("-sb-pixel-grid", "none");
        }
        if (r.nextInt(6) == 0) {
            root.style("-sb-font-grid", "none");
        }
        Scene s = scene("random-" + seed, 60 + r.nextInt(200), 60 + r.nextInt(160), root);
        s.scale = pick(r, 1f, 1f, 1.25f, 1.5f, 0.75f, 2f, 1.1f);
        s.textScale = pick(r, 1f, 1f, 1f, 1.2f, 0.8f);
        s.reducedMotion = r.nextInt(8) == 0;
        s.backdrop = pick(r, 0xFF405060, 0xFFFFFFFF, 0xFF000000, 0);
        double t = r.nextDouble() * 2;
        s.clocks = new double[]{t, t + r.nextDouble() * 0.4};
        long seedOfActs = r.nextLong();
        return s.act((frame, v) -> {
            Random a = new Random(seedOfActs + frame);
            List<UiElement> all = v.instance().elements();
            for (int i = 0; i < 1 + all.size() / 3; i++) {
                UiElement e = all.get(a.nextInt(all.size()));
                switch (a.nextInt(4)) {
                    case 0 -> e.setEnabled(a.nextInt(3) != 0);
                    case 1 -> e.scrollTo(a.nextFloat() * 60, a.nextFloat() * 90);
                    default -> e.setState(pick(a, "hover", "active", "focus-visible", "invalid", "focus"), a.nextInt(3) != 0);
                }
            }
            if (a.nextInt(3) == 0) {
                v.instance().setPointer(a.nextFloat() * 200, a.nextFloat() * 150);
            }
        });
    }

    @SafeVarargs
    private static <T> T pick(Random r, T... of) {
        return of[r.nextInt(of.length)];
    }

    private static Object length(Random r, double max) {
        double v = Math.round(r.nextDouble() * max * 4) / 4.0;
        return switch (r.nextInt(5)) {
            case 0 -> (int) v + "dpx";
            default -> v;
        };
    }

    private static N tree(Random r, int[] ids, int depth) {
        String type = depth == 0 ? "Box" : pick(r, "Box", "Box", "Label", "Label", "Image", "Image", "Button", "ScrollView", "TextField", "DrawProvider", "t:Slot", "Canvas");
        N n = node("n" + ids[0]++, type);
        chance(r, 3, () -> n.style("width", r.nextInt(6) == 0 ? "50%" : length(r, 120)));
        chance(r, 3, () -> n.style("height", length(r, 80)));
        chance(r, 4, () -> n.style("background-color", pick(r, COLORS)));
        chance(r, 6, () -> n.style("background-image", pick(r, IMAGES)));
        chance(r, 5, () -> n.style("border-radius", length(r, 12)));
        chance(r, 5, () -> {
            n.style("border-color", pick(r, COLORS));
            boolean same = r.nextBoolean();
            Object w = length(r, 5);
            for (String side : new String[]{"left", "top", "right", "bottom"}) {
                n.style("border-" + side + "-width", same ? w : length(r, 5));
            }
        });
        chance(r, 12, () -> n.style("-sb-border-align", "center"));
        chance(r, 8, () -> n.style("opacity", r.nextInt(10) / 10.0));
        chance(r, 8, () -> n.style("-sb-tint", pick(r, COLORS)));
        chance(r, 9, () -> n.style("-sb-surface", pick(r, "panel", "inset", "button", "button-hover", "button-disabled", "stripes", "t:stripes", "none", "auto", "t:unknown")));
        chance(r, 9, () -> n.style("-sb-symbol", pick(r, "gear", "lock", "star", "info", "warning", "t:dot", "hand-point", "t:unknown", "none")));
        chance(r, 9, () -> {
            n.style("-sb-shadow-color", pick(r, COLORS));
            n.style("-sb-shadow-offset-x", r.nextInt(9) - 4).style("-sb-shadow-offset-y", length(r, 4));
            chance(r, 2, () -> n.style("-sb-shadow-blur", length(r, 3)));
        });
        chance(r, 9, () -> n.style("rotate", r.nextInt(360)));
        chance(r, 9, () -> n.style("scale", pick(r, 0.5, 1.3, 0.9, 0)));
        chance(r, 9, () -> n.style("translate-x", r.nextInt(21) - 10 + 0.4));
        chance(r, 9, () -> n.style("-sb-layer", r.nextInt(4) - 1));
        chance(r, 20, () -> n.style("-sb-anchor", "pointer").style("position", "absolute"));
        chance(r, 16, () -> n.style("visibility", pick(r, "hidden", "visible")));
        chance(r, 16, () -> n.style("display", "none"));
        chance(r, 6, () -> n.style("overflow", pick(r, "hidden", "scroll")));
        chance(r, 8, () -> n.style("-sb-clip", "antialias"));
        chance(r, 5, () -> n.style("-sb-image-scale", pick(r, "stretch", "nine-slice", "tile", "integer")));
        chance(r, 5, () -> n.style("-sb-sampling", pick(r, "nearest", "linear", "nearest-raw")));
        chance(r, 4, () -> n.style("color", pick(r, COLORS)));
        chance(r, 3, () -> n.style("font-size", r.nextInt(8) == 0 ? "13dpx" : length(r, 28)));
        chance(r, 8, () -> n.style("font", pick(r, "t:mono", "none", "t:nothing")));
        chance(r, 4, () -> n.style("text-align", pick(r, "left", "center", "right")));
        chance(r, 4, () -> n.style("-sb-text-effect", pick(r, "none", "title", "shadow")));
        chance(r, 6, () -> n.style("-sb-text-shadow-color", pick(r, COLORS)));
        chance(r, 3, () -> n.style("white-space", pick(r, "normal", "pre-wrap", "nowrap")));
        chance(r, 4, () -> n.style("text-overflow", pick(r, "ellipsis", "clip")));
        chance(r, 6, () -> n.style("-sb-max-lines", r.nextInt(3)));
        chance(r, 9, () -> n.style("line-height", length(r, 30)));
        chance(r, 12, () -> n.style("-sb-baseline", pick(r, "40%", 10, "7dpx")));
        chance(r, 6, () -> n.prop("status", pick(r, "success", "error", "warning", "info", "busy")));
        switch (type) {
            case "Label" -> n.prop("text", pick(r, TEXTS)).prop("rich", r.nextInt(3) == 0);
            case "Image" -> n.prop("source", pick(r, IMAGES));
            case "TextField" -> {
                n.prop("text", pick(r, TEXTS)).prop("placeholder", pick(r, TEXTS)).prop("multiline", r.nextInt(3) == 0).prop("password", r.nextInt(5) == 0);
                chance(r, 3, () -> n.style("-sb-caret", "underscore"));
                chance(r, 3, () -> n.style("padding-left", length(r, 8)).style("padding-top", length(r, 8)));
            }
            case "DrawProvider", "t:Slot" -> chance(r, 1, () -> n.prop("provider", pick(r, "t:box", "t:fail", "t:missing", "")));
            case "ScrollView" -> n.prop("horizontal", r.nextBoolean());
            case "Box" -> n.style("flex-direction", pick(r, "row", "column")).style("flex-wrap", pick(r, "wrap", "nowrap"));
            default -> {
            }
        }
        if (Set.of("Box", "Button", "ScrollView").contains(type) && depth < 4) {
            int kids = depth == 0 ? 3 + r.nextInt(4) : r.nextInt(4);
            for (int i = 0; i < kids; i++) {
                n.kids(tree(r, ids, depth + 1));
            }
        }
        return n;
    }

    private static void chance(Random r, int oneIn, Runnable then) {
        if (r.nextInt(oneIn) == 0) {
            then.run();
        }
    }
}
