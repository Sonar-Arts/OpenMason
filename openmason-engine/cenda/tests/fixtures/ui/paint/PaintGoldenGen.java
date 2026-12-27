package com.openmason.engine.ui.runtime.paint;

import com.openmason.engine.format.omui.OmuiArchive;
import com.openmason.engine.format.omui.UiAnimationClip.LoopMode;
import com.openmason.engine.format.omui.UiSpriteSheet.*;
import com.openmason.engine.format.omui.UiValue;
import com.openmason.engine.format.omui.io.DocumentCodec;
import com.openmason.engine.format.omui.io.StyleCodec;
import com.openmason.engine.ui.cenda.LuaValueWriter;
import com.openmason.engine.ui.masonry.*;
import com.openmason.engine.ui.paint.Typeface;
import com.openmason.engine.ui.rendering.RasterMasonryBackend;
import com.openmason.engine.ui.runtime.*;
import com.openmason.engine.ui.runtime.input.*;
import com.openmason.engine.ui.runtime.widget.*;

import javax.imageio.ImageIO;
import java.awt.image.BufferedImage;
import java.lang.foreign.*;
import java.lang.reflect.Method;
import java.nio.file.*;
import java.util.*;

import static com.openmason.engine.ui.runtime.paint.PaintGoldenHost.obj;

/**
 * Paints documents with the Java UiPainter and writes what ui_paint_test.cpp must reproduce.
 * Arguments: output file, number of random scenes, number of random traces of each kind, [folder for a PNG per frame, "" for
 * none, [first random seed]]. Run it in engine-ui with that module's test class path; golden.bin is "4 40".
 */
public final class PaintGoldenGen {

    static final int TILE = 64;
    static PaintGoldenHost host;
    static Typeface face;
    static Path pictures;

    public static void main(String[] a) throws Exception {
        Path fonts = Path.of("src/test/resources/fonts");
        face = Typeface.makeFromData(Files.readAllBytes(fonts.resolve("Minecraft.ttf")));
        host = new PaintGoldenHost(fonts);
        pictures = a.length > 3 && !a[3].isBlank() ? Path.of(a[3]).toAbsolutePath() : null;
        int first = a.length > 4 ? Integer.parseInt(a[4]) : 0;
        List<PaintGoldenScenes.Scene> scenes = new ArrayList<>(first == 0 ? PaintGoldenScenes.curated() : List.of());
        for (int i = 0; i < Integer.parseInt(a[1]); i++) {
            scenes.add(PaintGoldenScenes.random(first + i));
        }
        List<UiValue> out = new ArrayList<>();
        for (PaintGoldenScenes.Scene s : scenes) {
            out.add(scene(s));
        }
        int n = Integer.parseInt(a[2]);
        Map<String, UiValue> file = new LinkedHashMap<>();
        file.put("widgets", widgets());
        file.put("textures", new UiValue.Obj(host.textureValues));
        file.put("images", new UiValue.Obj(host.imageValues));
        Map<String, UiValue> f = new LinkedHashMap<>();
        host.fontFiles.forEach((k, v) -> f.put(k, UiValue.of(v)));
        file.put("fonts", new UiValue.Obj(f));
        file.put("documents", new UiValue.Arr(DOCUMENTS));
        file.put("scenes", new UiValue.Arr(out));
        file.put("layouts", new UiValue.Arr(layouts(n)));
        file.put("slices", new UiValue.Arr(slices(n)));
        file.put("frames", new UiValue.Arr(frames(n)));
        file.put("numbers", new UiValue.Arr(numbers(n)));
        file.put("fits", new UiValue.Arr(lines(n)));
        try (Arena arena = Arena.ofConfined()) {
            LuaValueWriter w = new LuaValueWriter(arena, 1 << 20);
            w.reset().value(new UiValue.Obj(file));
            Files.write(Path.of(a[0]), w.segment().asSlice(0, w.length()).toArray(ValueLayout.JAVA_BYTE));
            System.out.println(scenes.size() + " scenes, " + w.length() + " bytes");
        }
    }

    // ── scenes ──────────────────────────────────────────────────────────────

    /** Each document once: the same one is painted at several scales. */
    static final List<UiValue> DOCUMENTS = new ArrayList<>();

    static int shared(UiValue document) {
        UiValue.Obj o = (UiValue.Obj) document;
        Map<String, UiValue> anonymous = new LinkedHashMap<>(o.fields());
        anonymous.put("id", UiValue.of("t:doc"));
        UiValue d = new UiValue.Obj(anonymous);
        if (!DOCUMENTS.contains(d)) {
            DOCUMENTS.add(d);
        }
        return DOCUMENTS.indexOf(d);
    }

    static UiValue scene(PaintGoldenScenes.Scene s) throws Exception {
        MasonryEnvironment.installUiScale(() -> s.tooltipScale);
        RasterMasonryBackend backend = new RasterMasonryBackend(s.w, s.h, face, false);
        MasonryUI masonry = new MasonryUI(backend);
        MasonryContentMeasurer text = new MasonryContentMeasurer(() -> face, host);
        WidgetRegistry registry = WidgetRegistry.withBuiltIns().register(PaintGoldenHost.SLOT);
        UiRuntimeContext context = new UiRuntimeContext(registry, UiDocumentSource.of(s.components, Map.of()), List.of(), text, s.grid, null);
        List<UiValue> frames = new ArrayList<>();
        Map<String, UiValue> components = new LinkedHashMap<>();
        s.components.forEach((id, d) -> components.put(id, document(d)));
        Map<String, UiValue> canvases = new LinkedHashMap<>();
        try (UiDocumentView view = new UiDocumentView(UiDocumentInstance.instantiate(s.doc, context), new UiPainter(host, text))) {
            UiDocumentInstance ui = view.instance();
            ui.setPreferences(new UiPreferences(s.reducedMotion, s.textScale));
            s.canvases.forEach((key, c) -> {
                ui.attachCanvas(key, c);
                canvases.put(key, obj("floats", floats(c.floats()), "strings", strings(c.strings()), "textures", strings(c.textures())));
            });
            double clock = 0;
            for (int i = 0; i < s.clocks.length; i++) {
                double target = s.clocks[i];
                if (target < clock) { // back in time: a fresh clock is all Java allows, so rewind it by reflection
                    var field = Class.forName("com.openmason.engine.ui.runtime.UiDocumentInstance").getDeclaredField("clocks");
                    field.setAccessible(true);
                    field.set(ui, field.getType().getDeclaredConstructor().newInstance());
                    clock = 0;
                }
                ui.advanceClock(target - clock);
                clock = target;
                view.layout(s.w, s.h, s.scale, 1);
                s.act.accept(i, view);
                if (s.name.startsWith("random")) {
                    ui.update(); // pointer and states come from the scene itself, not the router
                } else {
                    view.layout(s.w, s.h, s.scale, 1);
                }
                host.prepared.clear();
                view.prepareProviders();
                backend.beginFrame(s.w, s.h, 1);
                backend.getCanvas().clear(s.backdrop);
                view.paint(masonry);
                if (backend.getCanvas().getSaveCount() != 1) {
                    throw new AssertionError(s.name + " left the canvas saved");
                }
                backend.endFrame();
                frames.add(frame(s, i, view, text, backend));
            }
            Map<String, UiValue> out = new LinkedHashMap<>();
            out.put("name", UiValue.of(s.name));
            out.put("size", floats(s.w, s.h, s.scale));
            out.put("backdrop", UiValue.of(s.backdrop & 0xFFFFFFFFL));
            out.put("reducedMotion", UiValue.of(s.reducedMotion));
            out.put("textScale", UiValue.of(s.textScale));
            out.put("tooltipScale", UiValue.of(s.tooltipScale));
            out.put("document", UiValue.of(shared(document(s.doc))));
            out.put("components", new UiValue.Obj(components));
            out.put("canvases", new UiValue.Obj(canvases));
            out.put("frames", new UiValue.Arr(frames));
            List<UiValue> findings = new ArrayList<>();
            for (UiRuntimeDiagnostic d : ui.diagnostics()) {
                findings.add(UiValue.of(d.severity() + " " + d.code() + " " + d.element() + ": " + d.message()));
            }
            out.put("findings", new UiValue.Arr(findings));
            return new UiValue.Obj(out);
        } finally {
            backend.dispose();
        }
    }

    /** What the frame showed: element state as it was painted, the input part's view, and the picture. */
    static UiValue frame(PaintGoldenScenes.Scene s, int index, UiDocumentView view, MasonryContentMeasurer text, RasterMasonryBackend backend)
        throws Exception {
        UiDocumentInstance ui = view.instance();
        Map<String, UiValue> elements = new LinkedHashMap<>();
        Map<String, UiValue> fields = new LinkedHashMap<>();
        StringBuilder rects = new StringBuilder();
        for (UiElement e : ui.elements()) {
            List<String> states = new ArrayList<>();
            for (String state : List.of("hover", "active", "focus", "focus-visible", "invalid")) {
                if (e.hasState(state)) {
                    states.add(state);
                }
            }
            Map<String, UiValue> m = new LinkedHashMap<>();
            if (!states.isEmpty()) {
                m.put("states", strings(states.toArray(String[]::new)));
            }
            if (!e.isEnabledSelf()) {
                m.put("disabled", UiValue.TRUE);
            }
            if (e.scrollX() != 0 || e.scrollY() != 0) {
                m.put("scroll", floats(e.scrollX(), e.scrollY()));
            }
            if (e.localStyle("display") != null) {
                m.put("display", e.localStyle("display"));
            }
            if (!m.isEmpty()) {
                elements.put(e.key(), new UiValue.Obj(m));
            }
            UiRect r = e.rect();
            for (float v : new float[]{r.x(), r.y(), r.width(), r.height()}) {
                rects.append(Integer.toHexString(Float.floatToRawIntBits(v))).append(' ');
            }
            TextFieldController tf = view.input().existingTextField(e);
            if (tf != null) {
                fields.put(e.key(), field(s, view, text, e, tf));
            }
        }
        Map<String, UiValue> out = new LinkedHashMap<>();
        out.put("clock", UiValue.of(s.clocks[index]));
        out.put("elements", new UiValue.Obj(elements));
        out.put("fields", new UiValue.Obj(fields));
        var px = ui.getClass().getDeclaredField("pointerX");
        var py = ui.getClass().getDeclaredField("pointerY");
        px.setAccessible(true);
        py.setAccessible(true);
        if (ui.pointerInside()) {
            out.put("pointer", floats(px.getFloat(ui), py.getFloat(ui)));
        }
        TooltipController.Tooltip t = view.input().tooltips().current();
        if (t != null) {
            out.put("tooltip", obj("text", t.text(), "x", t.x(), "y", t.y(), "focus", t.fromFocus()));
        }
        out.put("prepared", strings(host.prepared.toArray(String[]::new)));
        var next = ui.getClass().getDeclaredField("nextAnimationChange");
        var region = ui.getClass().getDeclaredField("animatedRegion");
        next.setAccessible(true);
        region.setAccessible(true);
        if (next.getDouble(ui) != Double.POSITIVE_INFINITY) {
            UiRect r = (UiRect) region.get(ui);
            out.put("next", new UiValue.Arr(List.of(UiValue.of(next.getDouble(ui)), UiValue.of(r.x()), UiValue.of(r.y()), UiValue.of(r.width()), UiValue.of(r.height()))));
        }
        out.put("rects", UiValue.of(String.format("%08x", fnv(rects.toString()))));
        int[] pixels = backend.premultipliedRgba();
        StringBuilder tiles = new StringBuilder();
        for (int ty = 0; ty < s.h; ty += TILE) {
            for (int tx = 0; tx < s.w; tx += TILE) {
                int h = 0x811C9DC5;
                for (int y = ty; y < Math.min(ty + TILE, s.h); y++) {
                    for (int x = tx; x < Math.min(tx + TILE, s.w); x++) {
                        h = (h ^ pixels[y * s.w + x]) * 0x01000193;
                    }
                }
                tiles.append(String.format("%08x", h));
            }
        }
        out.put("tiles", UiValue.of(tiles.toString()));
        if (pictures != null) {
            BufferedImage img = new BufferedImage(s.w, s.h, BufferedImage.TYPE_INT_ARGB);
            for (int i = 0; i < pixels.length; i++) {
                img.setRGB(i % s.w, i / s.w, backend.colorAt(i % s.w, i / s.w));
            }
            ImageIO.write(img, "png", pictures.resolve(s.name + "." + index + ".png").toFile());
        }
        return new UiValue.Obj(out);
    }

    static UiValue field(PaintGoldenScenes.Scene s, UiDocumentView view, MasonryContentMeasurer text, UiElement e, TextFieldController tf) {
        TextLineMetrics m = text.textLine(e, s.scale);
        boolean multiline = e.prop("multiline") instanceof UiValue.Bool b && b.value();
        TextFieldGeometry g = TextFieldGeometry.of(e, m, s.scale, multiline);
        Map<String, UiValue> f = new LinkedHashMap<>();
        f.put("shown", UiValue.of(tf.displayText()));
        f.put("scroll", UiValue.of(tf.scrollX(g, m)));
        if (e.hasState("focus") && tf.model().hasSelection()) {
            f.put("selection", floats(tf.displayIndex(tf.model().selectionStart()), tf.displayIndex(tf.model().selectionEnd())));
        }
        if (tf.model().isComposing()) {
            int start = tf.displayIndex(tf.model().compositionStart());
            f.put("preedit", floats(start, start + tf.model().preedit().length()));
        }
        if (tf.caretVisible(view.input().time(), view.input().settings().caretBlinkInterval(), s.reducedMotion)) {
            f.put("caret", UiValue.of(tf.displayCaret()));
        }
        return new UiValue.Obj(f);
    }

    // ── traces of the pure parts ────────────────────────────────────────────

    /** Widths no two texts share by accident: 5 per UTF-16 unit, more for wide ones and bold. */
    static float width(String t, TextLayout.Span style) {
        float w = 0;
        for (int i = 0; i < t.length(); i++) {
            w += 5 + t.charAt(i) % 7 * 0.3f + (style.bold() ? 1.5f : 0);
        }
        return w;
    }

    static final String[] PIECES = {"a", "word", " ", "  ", "\n", "\t", "\r\n", "Incomprehensible", "[b]", "[/b]", "[i]", "[/i]", "[u]", "[/u]", "[color=#FF0000]", "[color=#00ff0080]",
        "[/color]", "[x]", "[", "]", "\\[", "\\\\", "\\", "[color=#12]", "[B]", "[COLOR=#ABCDEF]", "[color=#+1-345]", "[color=#-12345]", "[color=#11223344f]", "[color=#112233-1]", "e\u0301", "\uD83D\uDE00", "\uD83D\uDC68\u200D\uD83D\uDC69",
        "\uD83C\uDDE9\uD83C\uDDEA", "\u00E9", "\u3000", "\u00A0", "\u2007", "\u2003", "wide\u4E00\u4E8C"};

    static List<UiValue> layouts(int n) {
        Random r = new Random(11);
        List<UiValue> out = new ArrayList<>();
        for (int i = 0; i < n; i++) {
            StringBuilder t = new StringBuilder();
            for (int k = r.nextInt(12); k >= 0; k--) {
                t.append(PIECES[r.nextInt(PIECES.length)]);
            }
            boolean rich = r.nextBoolean();
            boolean ellipsis = r.nextBoolean();
            int mode = r.nextInt(3);
            int max = r.nextInt(4);
            float width = r.nextInt(8) == 0 ? Float.POSITIVE_INFINITY : r.nextInt(5) == 0 ? r.nextInt(8) : r.nextFloat() * 160;
            TextLayout.Result res = TextLayout.layout(TextLayout.parse(t.toString(), rich), TextLayout.WhiteSpace.values()[mode], width, max, ellipsis, PaintGoldenGen::width);
            StringBuilder s = new StringBuilder();
            s.append(Integer.toHexString(Float.floatToRawIntBits(res.width())));
            for (TextLayout.Line line : res.lines()) {
                s.append("\n/").append(Integer.toHexString(Float.floatToRawIntBits(line.width())));
                for (TextLayout.Run run : line.runs()) {
                    TextLayout.Span p = run.style();
                    s.append('|').append(p.bold() ? "b" : "").append(p.italic() ? "i" : "").append(p.underline() ? "u" : "").append(p.hasColor() ? Integer.toHexString(p.color()) : "")
                        .append(':').append(Integer.toHexString(Float.floatToRawIntBits(run.x()))).append(':').append(Integer.toHexString(Float.floatToRawIntBits(run.width()))).append(':').append(run.text());
                }
            }
            out.add(obj("text", t.toString(), "rich", rich, "ellipsis", ellipsis, "mode", mode, "max", max, "width", Float.isInfinite(width) ? -1 : width, "result", s.toString()));
        }
        return out;
    }

    static List<UiValue> slices(int n) {
        Random r = new Random(12);
        List<UiValue> out = new ArrayList<>();
        for (int i = 0; i < n; i++) {
            int w = 1 + r.nextInt(20);
            int h = 1 + r.nextInt(20);
            Slice s = new Slice(r.nextInt(w + 1), r.nextInt(h + 1), 0, 0);
            s = new Slice(s.left(), s.top(), r.nextInt(w - s.left() + 1), r.nextInt(h - s.top() + 1));
            Fill edges = Fill.values()[r.nextInt(2)];
            Fill center = Fill.values()[r.nextInt(3)];
            ScaleMode mode = ScaleMode.values()[r.nextInt(4)];
            boolean snap = r.nextBoolean();
            boolean whole = r.nextBoolean();
            float[] d = {r.nextInt(50), r.nextInt(50), r.nextInt(90), r.nextInt(90)};
            for (int k = 0; k < 4 && !whole; k++) {
                d[k] += r.nextInt(8) / 8f + r.nextFloat() * 0.1f;
            }
            float kx = r.nextFloat() * 4;
            float ky = r.nextBoolean() ? kx : r.nextFloat() * 4;
            double px = r.nextInt(5) / 4.0;
            StringBuilder t = new StringBuilder();
            for (SpriteSlices.Patch p : SpriteSlices.layout(2, 3, w, h, s, edges, center, mode, px, 1 - px, new UiRect(d[0], d[1], d[2], d[3]), kx, ky, snap)) {
                t.append(p.sx()).append(' ').append(p.sy()).append(' ').append(p.sw()).append(' ').append(p.sh());
                for (float v : new float[]{p.dx(), p.dy(), p.dw(), p.dh(), p.tiled() ? p.tileKx() : 0, p.tiled() ? p.tileKy() : 0}) {
                    t.append(' ').append(Integer.toHexString(Float.floatToRawIntBits(v)));
                }
                t.append(p.tileX() ? " x" : "").append(p.tileY() ? " y" : "").append('\n');
            }
            out.add(new UiValue.Arr(List.of(UiValue.of(w), UiValue.of(h), UiValue.of(s.left()), UiValue.of(s.top()), UiValue.of(s.right()), UiValue.of(s.bottom()), UiValue.of(edges.ordinal()),
                UiValue.of(center.ordinal()), UiValue.of(mode.ordinal()), UiValue.of(px), UiValue.of(d[0]), UiValue.of(d[1]), UiValue.of(d[2]), UiValue.of(d[3]), UiValue.of(kx), UiValue.of(ky), UiValue.of(snap),
                UiValue.of(t.toString()))));
        }
        return out;
    }

    static List<UiValue> frames(int n) {
        Random r = new Random(13);
        List<UiValue> out = new ArrayList<>();
        for (int i = 0; i < n; i++) {
            List<Frame> f = new ArrayList<>();
            List<UiValue> d = new ArrayList<>();
            for (int k = r.nextInt(6); k > 0; k--) {
                double t = r.nextInt(4) == 0 ? 0.1 : r.nextDouble();
                f.add(new Frame(0, 0, t));
                d.add(UiValue.of(t));
            }
            LoopMode loop = List.of(LoopMode.LOOP, LoopMode.ONCE, LoopMode.PING_PONG).get(r.nextInt(3));
            double time = r.nextInt(3) == 0 ? r.nextInt(30) * 0.1 : r.nextDouble() * 9 - 0.5;
            double next = SpriteFrames.nextChange(f, loop, time);
            out.add(new UiValue.Arr(List.of(new UiValue.Arr(d), UiValue.of(loop.wire()), UiValue.of(time), UiValue.of(SpriteFrames.frameAt(f, loop, time)), UiValue.of(Double.isInfinite(next) ? -1 : next))));
        }
        return out;
    }

    static List<UiValue> numbers(int n) throws Exception {
        Method number = CanvasPainter.class.getDeclaredMethod("number", float.class, int.class);
        number.setAccessible(true);
        Random r = new Random(14);
        List<UiValue> out = new ArrayList<>();
        for (int i = 0; i < n; i++) {
            float v = switch (r.nextInt(4)) {
                case 0 -> r.nextInt(2000) / 16f - 60;
                case 1 -> r.nextFloat() * 1e6f;
                case 2 -> (r.nextFloat() - 0.5f) * 0.01f;
                default -> (r.nextFloat() - 0.5f) * 300;
            };
            int d = r.nextInt(9) - 1;
            out.add(new UiValue.Arr(List.of(UiValue.of(v), UiValue.of(d), UiValue.of((String) number.invoke(null, v, d)))));
        }
        return out;
    }

    /** Real fonts: widths, the ASCII fold, and positions in a line. */
    static List<UiValue> lines(int n) throws Exception {
        Random r = new Random(15);
        List<UiValue> out = new ArrayList<>();
        try (MasonryContentMeasurer text = new MasonryContentMeasurer(() -> face, host);
             UiDocumentInstance ui = UiDocumentInstance.instantiate(UiDocs.screen("t:f", UiDocs.box("r").kids(UiDocs.node("f", "TextField"), UiDocs.node("m", "TextField").style("font", "t:mono"))),
                 UiRuntimeContext.basic())) {
            ui.setMetrics(new UiMetrics(100, 100, 1, 1));
            ui.update();
            for (int i = 0; i < n; i++) {
                StringBuilder t = new StringBuilder();
                for (int k = r.nextInt(8); k >= 0; k--) {
                    t.append(r.nextInt(3) == 0 ? PIECES[r.nextInt(PIECES.length)] : new String[]{"\u2014", "\u00D7", "\u2026", "Ab", "\u200B", "i", "\u20AC", "\u2193"}[r.nextInt(8)]);
                }
                String key = r.nextBoolean() ? "f" : "m";
                float scale = 0.5f + r.nextInt(8) / 4f;
                TextLineMetrics m = text.textLine(ui.find(key), scale);
                int at = r.nextInt(t.length() + 2);
                float x = r.nextFloat() * 120;
                out.add(new UiValue.Arr(List.of(UiValue.of(key), UiValue.of(scale), UiValue.of(t.toString()), UiValue.of(at), UiValue.of(x), UiValue.of(m.measure().advance(t.toString(), at)),
                    UiValue.of(m.measure().indexAt(t.toString(), x)), UiValue.of(m.lineHeight()), UiValue.of(m.ascent()))));
            }
        }
        return out;
    }

    // ── values ──────────────────────────────────────────────────────────────

    static UiValue floats(float... v) {
        List<UiValue> out = new ArrayList<>();
        for (float f : v) {
            out.add(UiValue.of(f));
        }
        return new UiValue.Arr(out);
    }

    static UiValue strings(String... v) {
        return new UiValue.Arr(Arrays.stream(v).map(s -> (UiValue) UiValue.of(s)).toList());
    }

    static int fnv(String s) {
        int h = 0x811C9DC5;
        for (int i = 0; i < s.length(); i++) {
            h = (h ^ s.charAt(i)) * 0x01000193;
        }
        return h;
    }

    /** As NativeUi writes them. */
    static UiValue document(OmuiArchive a) {
        try {
            Method m = NativeUi.class.getDeclaredMethod("document", OmuiArchive.class);
            m.setAccessible(true);
            return (UiValue) m.invoke(null, a);
        } catch (ReflectiveOperationException e) {
            throw new IllegalStateException(e);
        }
    }

    static UiValue widgets() throws Exception {
        Method m = NativeUi.class.getDeclaredMethod("widgets", UiRuntimeContext.class);
        m.setAccessible(true);
        return (UiValue) m.invoke(null, new UiRuntimeContext(WidgetRegistry.withBuiltIns().register(PaintGoldenHost.SLOT), null, null, null, 1, null));
    }
}
