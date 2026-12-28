import com.openmason.engine.format.omui.*;
import com.openmason.engine.format.omui.io.*;
import com.openmason.engine.format.sbui.*;
import java.nio.file.*;
import java.util.*;

/** Records what the old Java format layer makes of real, mutated and broken archives. */
public class FormatRecorder {
    static final List<UiValue> cases = new ArrayList<>();
    static final Random rnd = new Random(201);
    static UiValue s(String x) { return x == null ? UiValue.NULL : UiValue.of(x); }
    static UiValue n(double x) { return UiValue.of(x); }
    static UiValue arr(UiValue... v) { return new UiValue.Arr(List.of(v)); }
    static UiValue obj(Object... kv) {
        Map<String, UiValue> m = new LinkedHashMap<>();
        for (int i = 0; i < kv.length; i += 2) if (kv[i + 1] != null) m.put((String) kv[i], (UiValue) kv[i + 1]);
        return new UiValue.Obj(m);
    }
    static UiValue findings(List<UiDiagnostic> d) {
        List<UiValue> out = new ArrayList<>();
        for (UiDiagnostic x : d) out.add(s(x.severity().name().charAt(0) + "|" + x.code() + "|" + x.entry() + "|" + x.pointer() + "|" + x.message()));
        return new UiValue.Arr(out);
    }
    /** What reading and writing again gives: [refusal or null, findings, sha of the written archive]. */
    static UiValue omui(java.util.concurrent.Callable<OmuiReader.Result> read) throws Exception {
        try {
            OmuiReader.Result r = read.call();
            String sha;
            try { sha = UiBytes.sha256(OmuiWriter.write(r.archive())); } catch (UiFormatException e) { sha = "refused " + findings(e.diagnostics()); }
            return arr(UiValue.NULL, findings(r.diagnostics()), s(sha));
        } catch (UiFormatException e) {
            return arr(s(e.getMessage().split(": ")[0]), findings(e.diagnostics()), UiValue.NULL);
        }
    }
    static UiValue sbui(java.util.concurrent.Callable<SbuiReader.Result> read) throws Exception {
        try {
            SbuiReader.Result r = read.call();
            List<UiValue> stale = new ArrayList<>();
            r.staleDerived().forEach(x -> stale.add(s(x.entry())));
            String sha;
            try { sha = UiBytes.sha256(SbuiWriter.write(r.archive())); } catch (UiFormatException e) { sha = "refused"; }
            String portable;
            try { portable = UiBytes.sha256(OmuiWriter.write(SbuiImporter.importPortable(r.archive()).document())); } catch (UiFormatException e) { portable = "refused"; }
            String again;
            try { again = UiBytes.sha256(SbuiWriter.write(SbuiExporter.export(r.archive().source(), SbuiExporter.Options.shared()).archive())); } catch (UiFormatException e) { again = "refused"; }
            return arr(UiValue.NULL, findings(r.diagnostics()), s(sha), new UiValue.Arr(stale), s(portable), s(again));
        } catch (UiFormatException e) {
            return arr(s(e.getMessage().split(": ")[0]), findings(e.diagnostics()), UiValue.NULL);
        }
    }
    static final UiValue[] ODD = {UiValue.NULL, UiValue.TRUE, UiValue.FALSE, n(-1), n(0), n(1), n(2.5), n(1e9), n(7201), s(""), s("*"), s("a b"), s("a"), s("-x"), s("9a"), s("x:y"), s("x:y/z#n"),
        s("var(--c)"), s("50%"), s("3dpx"), s("#12345"), s("#112233"), s("auto"), s("scroll"), s("embedded"), s("shared"), s("component"), s("style:opacity"), s("prop:text"), s("class:"),
        s("Button:hover"), s("Box > .a, #b:invalid"), s("Box >"), s("a..b"), s("../x"), s("con"), s("\u00e9t\u00e9"), new UiValue.Arr(List.of()), new UiValue.Obj(Map.of()), arr(n(1), n(2)), arr(n(0), n(0), n(1), n(1)), arr(s("b"), s("a"), s("b"))};
    static final String[] KEYS = {"unknownField", "name", "classes", "style", "props", "bindings", "instance", "children", "default", "requires", "optional", "fallback", "license", "bezier", "easing", "slots",
        "overrides", "params", "events", "tooltip", "textKey", "rich", "-sb-layer", "-sb-surface", "white-space", "overflow", "background-image", "font", "opacity", "--x", "typeVersion", "size", "entry", "clip", "reduced", "element", "loop"};
    record Edit(String entry, List<Object> path, String op, UiValue value) {
        UiValue json() {
            List<UiValue> p = new ArrayList<>();
            for (Object o : path) p.add(o instanceof Integer i ? n(i) : s((String) o));
            return obj("e", s(entry), "p", new UiValue.Arr(p), "op", s(op), "v", value);
        }
    }
    static UiValue apply(UiValue v, List<Object> path, int i, String op, UiValue value) {
        Object k = path.get(i);
        boolean last = i == path.size() - 1;
        if (k instanceof Integer at) {
            List<UiValue> items = new ArrayList<>(((UiValue.Arr) v).items());
            if (!last) items.set(at, apply(items.get(at), path, i + 1, op, value));
            else if (op.equals("remove")) items.remove((int) at);
            else if (op.equals("repeat")) items.add(at, items.get(at));
            else items.set(at, value);
            return new UiValue.Arr(items);
        }
        Map<String, UiValue> f = new TreeMap<>(UiValue.KEY_ORDER);
        f.putAll(((UiValue.Obj) v).fields());
        if (!last) f.put((String) k, apply(f.get(k), path, i + 1, op, value));
        else if (op.equals("remove")) f.remove(k);
        else f.put((String) k, value);
        return new UiValue.Obj(f);
    }
    static Edit edit(String entry, UiValue root) {
        List<Object> path = new ArrayList<>();
        UiValue v = root;
        while (true) {
            int size = v instanceof UiValue.Obj o ? o.fields().size() : v instanceof UiValue.Arr a ? a.items().size() : 0;
            boolean stop = size == 0 || (!path.isEmpty() && rnd.nextInt(6) == 0);
            if (stop) break;
            int at = rnd.nextInt(size);
            if (v instanceof UiValue.Obj o) { String k = new ArrayList<>(o.fields().keySet()).get(at); path.add(k); v = o.get(k); }
            else { path.add(at); v = ((UiValue.Arr) v).items().get(at); }
        }
        if (path.isEmpty()) return null;
        boolean inArray = path.getLast() instanceof Integer;
        int kind = rnd.nextInt(10);
        if (v instanceof UiValue.Obj && kind < 5) { path.add(KEYS[rnd.nextInt(KEYS.length)]); return new Edit(entry, path, "set", ODD[rnd.nextInt(ODD.length)]); }
        if (kind < 6) return new Edit(entry, path, "remove", null);
        if (inArray && kind < 8) return new Edit(entry, path, "repeat", null);
        return new Edit(entry, path, "set", ODD[rnd.nextInt(ODD.length)]);
    }
    static Map<String, byte[]> unzip(byte[] b) { return ArchiveIO.read(b, ArchiveLimits.DEFAULT, new UiDiagnostics()); }
    static boolean json(String name) { return name.endsWith(".json"); }

    public static void main(String[] a) throws Exception {
        Path out = Path.of(a[0]);
        Map<String, Path> files = new TreeMap<>();
        for (int i = 1; i < a.length; i++) {
            Path root = Path.of(a[i]);
            String tag = i == 1 ? "ui/" : "game/";
            try (var w = Files.walk(root)) { w.filter(p -> p.toString().matches(".*\\.(omui|sbui)")).forEach(p -> files.put(tag + root.relativize(p), p)); }
        }
        List<UiValue> whole = new ArrayList<>(), edits = new ArrayList<>(), broken = new ArrayList<>(), upgrades = new ArrayList<>(), sheets = new ArrayList<>();
        for (var f : files.entrySet()) {
            byte[] b = Files.readAllBytes(f.getValue());
            boolean isSbui = f.getKey().endsWith(".sbui");
            whole.add(obj("file", s(f.getKey()), "result", isSbui ? sbui(() -> SbuiReader.read(b, SbuiReader.Options.EDITOR)) : omui(() -> OmuiReader.read(b)), "digest", s(ArchiveDigest.of(bytes(unzip(b))))));
            try { var u = OmuiUpgrader.upgrade(b); upgrades.add(obj("file", s(f.getKey()), "stages", s(u.stages().toString()), "sha", s(UiBytes.sha256(OmuiWriter.write(u.archive()))), "findings", findings(u.diagnostics()))); }
            catch (UiFormatException e) { upgrades.add(obj("file", s(f.getKey()), "refused", s(e.getMessage().split(": ")[0]), "findings", findings(e.diagnostics()))); }
            // one to three edits of a JSON entry
            Map<String, byte[]> outer = unzip(b);
            for (int k = 0; k < (isSbui ? 60 : 110); k++) {
                boolean inner = isSbui && rnd.nextInt(3) > 0;
                Map<String, byte[]> entries = new LinkedHashMap<>(outer);
                if (inner) entries = unzip(outer.get(outer.keySet().stream().filter(x -> x.startsWith("source/")).findFirst().get()));
                List<UiValue> done = new ArrayList<>();
                for (int e = 1 + rnd.nextInt(3); e > 0; e--) {
                    List<String> names = entries.keySet().stream().filter(FormatRecorder::json).toList();
                    String name = names.get(rnd.nextInt(names.size()));
                    UiValue root = CanonicalJson.parse(entries.get(name), name, new UiDiagnostics());
                    Edit ed = edit(name, root);
                    if (ed == null) continue;
                    entries.put(name, CanonicalJson.write(apply(root, ed.path, 0, ed.op, ed.value)));
                    done.add(ed.json());
                }
                final Map<String, byte[]> in = entries;
                UiValue r = isSbui && !inner ? sbui(() -> SbuiReader.fromEntries(in, SbuiReader.Options.EDITOR))
                    : f.getKey().contains("draft") && !f.getKey().contains("upgraded") ? upgraded(in) : omui(() -> OmuiReader.fromEntries(in, ArchiveLimits.DEFAULT));
                edits.add(obj("file", s(f.getKey()), "inner", UiValue.of(inner), "edits", new UiValue.Arr(done), "result", r));
            }
            // bytes flipped, cut and moved
            for (int k = 0; k < 40; k++) {
                byte[] c = b.clone();
                int at = k % 4 == 3 ? Math.max(0, c.length - 1 - rnd.nextInt(Math.min(c.length, 400))) : rnd.nextInt(c.length);
                int to = rnd.nextInt(256);
                if (k % 8 == 0) c = Arrays.copyOf(c, at); else c[at] = (byte) to;
                final byte[] in = c;
                UiDiagnostics d = new UiDiagnostics();
                Map<String, byte[]> e = null;
                try { e = ArchiveIO.read(in, ArchiveLimits.DEFAULT, d); } catch (RuntimeException x) { d.error(UiDiagnostic.Code.TRUNCATED_ARCHIVE, "", "", "threw " + x); }
                broken.add(obj("file", s(f.getKey()), "at", n(at), "to", k % 8 == 0 ? n(-1) : n(to), "digest", s(e == null || d.hasErrors() ? null : ArchiveDigest.of(bytes(e))), "findings", findings(d.list())));
            }
        }
        for (int i = 1; i < a.length; i++) {
            Path root = Path.of(a[i]);
            String tag = i == 1 ? "ui/" : "game/";
            List<Path> all;
            try (var w = Files.walk(root)) { all = w.filter(p -> p.toString().endsWith(".sprites.json")).sorted().toList(); }
            for (Path p : all) {
                UiValue root0 = CanonicalJson.parse(Files.readAllBytes(p), "x", new UiDiagnostics());
                for (int k = 0; k < 150; k++) {
                    List<UiValue> done = new ArrayList<>();
                    UiValue v = root0;
                    if (k > 0) { Edit ed = edit("x", v); if (ed != null) { v = apply(v, ed.path, 0, ed.op, ed.value); done.add(ed.json()); } }
                    UiDiagnostics d = new UiDiagnostics();
                    UiSpriteSheet sheet = SpriteSheetCodec.read(CanonicalJson.write(v), "x", d);
                    int w = 1 + rnd.nextInt(80), h = 1 + rnd.nextInt(80);
                    var check = UiSpriteSheets.check(sheet, w, h, "x");
                    sheets.add(obj("file", s(tag + root.relativize(p)), "edits", new UiValue.Arr(done), "findings", findings(d.list()), "sha", s(UiBytes.sha256(SpriteSheetCodec.write(sheet))), "w", n(w), "h", n(h), "check", findings(check.diagnostics())));
                }
            }
        }
        // numbers as text, both ways
        List<UiValue> numbers = new ArrayList<>();
        for (int k = 0; k < 3000; k++) {
            double x = switch (k % 5) { case 0 -> rnd.nextInt(2000) / 100.0; case 1 -> Double.longBitsToDouble(rnd.nextLong()); case 2 -> rnd.nextGaussian() * Math.pow(10, rnd.nextInt(50) - 25); case 3 -> (double) rnd.nextFloat(); default -> rnd.nextLong() >> rnd.nextInt(60); };
            if (Double.isFinite(x)) numbers.add(arr(s(Long.toHexString(Double.doubleToLongBits(x))), s(CanonicalJson.number(x))));
        }
        String[] texts = {"", " ", "1", "01", "-", "-0", "1.", ".5", "1e", "1e5", "1E+5", "1e400", "-1e400", "1e-400", "0e999", "9007199254740992", "9007199254740993", "-9007199254740993", "1".repeat(64), "1".repeat(65), "0." + "1".repeat(62), "0." + "1".repeat(63), "[1,]", "[,1]", "{\"a\":1,}", "{\"a\":1,\"a\":2}", "{\"b\":1,\"a\":2,\"b\":3}", "{a:1}",
            "{\"a\" 1}", "[1 2]", "[1] 2", "[1]]", "nul", "nulls", "true", "True", "\"\\x\"", "\"\\u12\"", "\"\\ud83d\\ude00\"", "\"\\ud83d\"", "\"\\ude00\"", "\"\\ud83dx\"", "\"\\ud83d\\u0041\"", "\"a\nb\"", "\"a\tb\"", "\"\\/\\b\\f\\n\\r\\t\"", "\"abc", "\"\u007f\u0080\ud83d\ude00\"", "[\"\\u0000\\u001f\"]", "/*c*/1", "NaN", "Infinity", "+1", "[", "{", "{\"a\"", "{\"a\":", "\ufeff1", "[".repeat(256) + "]".repeat(256), "[".repeat(257) + "]".repeat(257), "{\"a\":".repeat(256) + "1" + "}".repeat(256), "1x", "1_", "1-", "-a", "--1", "'a'", "[1;2]", "\u00a01", "1\u00a0"};
        List<UiValue> json = new ArrayList<>();
        for (String t : texts) {
            UiDiagnostics d = new UiDiagnostics();
            UiValue v = CanonicalJson.parse(t.getBytes(java.nio.charset.StandardCharsets.UTF_8), "t", d);
            json.add(arr(s(t), v == null ? UiValue.NULL : s(new String(CanonicalJson.write(v), java.nio.charset.StandardCharsets.UTF_8)), findings(d.list())));
        }
        // names, ids, references
        String[] words = {"a", "A", "_", "-", "-a", "9", "a9", "a-b", "a.b", ".a", "a.", "a/b", "/a", "a/", "a//b", "a:b", "a:b/c", "a:b/c.d", "a:b/.c", "a:.b", ":b", "a:", "a:b:c", "A:b", "a:B", "sb:Item", "sb:item", "Item9", "It_em", "con", "CON", "con.txt", "com1", "com10", "lpt9.a.b", "a b", "a ", " a", "a\\b", "a?", "a\u0001", "\u00e9", "\u00c9", "..", ".", "a/../b", "a/./b", "x".repeat(64), "x".repeat(65), "x".repeat(255), "x".repeat(256), "a:" + "x".repeat(64), "a:" + "x".repeat(65),
            "a.b.c", ".a.b", "a[0]", "a[01]", "a[1].b", "a[", "a[]", "a[1", "a[123456789]", "a[1234567890]", "a..b", "a.9", "prop:a", "style:", "class:9", "event:x", "prop:a:b", "a:b#c", "a:b#", "#c", "a:b#c#d", "a:b#9", "assets/x.png", "manifest.json", "--a", "--", "--a b", "var(--a)", "10%", "010%", "-0.5%", "1.%", "2dpx", "-2.5dpx", "02dpx", "auto", "none", "nearest-raw", "*", "Box", "Box.a", "Box .a", "Box>.a", "Box > .a", "Box >", "> Box", "Box,,a", "Box, .a", ".a:hover", ".a:nope", ".a:custom", "#a#b", "a", "*.a", "Box:focus-visible", "Box:focus-visiblex", ".a\u00e9", "\u00e9", "Box + a", ".9", ".", ":", "Box\t.a", " Box ", "x".repeat(1025)};
        List<UiValue> names = new ArrayList<>();
        UiSpriteSheet none = null;
        for (String w : words) {
            UiSpriteRef ref = UiSpriteRef.parse(w);
            names.add(arr(s(w), s(EntryPaths.problem(w)), UiValue.of(OmuiFormat.LOGICAL_ID.matcher(w).matches()), UiValue.of(OmuiFormat.LOCAL_ID.matcher(w).matches()), UiValue.of(OmuiFormat.PART_ID.matcher(w).matches()),
                UiValue.of(OmuiFormat.WIDGET_TYPE.matcher(w).matches()), UiValue.of(UiPaths.isDataPath(w)), UiValue.of(UiPaths.isOverrideTarget(w)), s(UiPaths.targetProblem(w)), UiValue.of(UiSelectors.isIdent(w)), s(ref == null ? null : ref.sheet() + " " + ref.name()),
                s(UiSelectors.problem(w, Set.of("custom"))), s(UiFeatures.forSelector(w)), UiValue.of(UiStyleProperties.isThemeName(w)), UiValue.of(UiStyleProperties.isCustom(w))));
        }
        List<UiValue> styles = new ArrayList<>();
        for (String p : UiStyleProperties.names()) {
            StringBuilder sb = new StringBuilder();
            for (UiValue v : ODD) sb.append(UiStyleProperties.problem(p, v)).append(';').append(UiFeatures.forStyle(p, v)).append('\n');
            for (String w : words) sb.append(UiStyleProperties.problem(p, UiValue.of(w))).append(';').append(UiFeatures.forStyle(p, UiValue.of(w))).append('\n');
            styles.add(arr(s(p), s(UiBytes.sha256(sb.toString().getBytes(java.nio.charset.StandardCharsets.UTF_8)))));
        }
        UiValue all = obj("odd", arr(ODD), "whole", new UiValue.Arr(whole), "upgrades", new UiValue.Arr(upgrades), "edits", new UiValue.Arr(edits), "broken", new UiValue.Arr(broken), "sheets", new UiValue.Arr(sheets), "numbers", new UiValue.Arr(numbers), "json", new UiValue.Arr(json), "names", new UiValue.Arr(names), "styles", new UiValue.Arr(styles));
        // one line a value of each list
        StringBuilder sb = new StringBuilder();
        for (var e : ((UiValue.Obj) all).fields().entrySet()) for (UiValue v : ((UiValue.Arr) e.getValue()).items()) sb.append(e.getKey()).append('\t').append(line(v)).append('\n');
        Files.writeString(out, sb);
        System.out.println(whole.size() + " files, " + edits.size() + " edits, " + broken.size() + " broken, " + sheets.size() + " sheets, " + numbers.size() + " numbers; " + sb.length() + " chars");
    }
    static UiValue upgraded(Map<String, byte[]> in) throws Exception {
        byte[] z = ArchiveIO.write(bytes(in));
        return omui(() -> { var u = OmuiUpgrader.upgrade(z); return new OmuiReader.Result(u.archive(), u.diagnostics()); });
    }
    static Map<String, UiBytes> bytes(Map<String, byte[]> m) { Map<String, UiBytes> o = new LinkedHashMap<>(); m.forEach((k, v) -> o.put(k, UiBytes.copyOf(v))); return o; }
    static String line(UiValue v) {
        // canonical text without its line breaks: strings hold none unescaped
        return Arrays.stream(new String(CanonicalJson.write(v), java.nio.charset.StandardCharsets.UTF_8).split("\n")).map(String::strip).reduce("", String::concat);
    }
}
