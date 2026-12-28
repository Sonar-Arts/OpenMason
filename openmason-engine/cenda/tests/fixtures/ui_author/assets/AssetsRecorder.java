import com.openmason.engine.format.omui.*;
import com.openmason.engine.format.omui.OmuiArchive.UiDependencies;
import com.openmason.engine.format.omui.UiDependency.Kind;
import com.openmason.engine.format.omui.UiDependency.Mode;
import com.openmason.engine.format.omui.UiManifest.HostRequirement;
import com.openmason.engine.format.omui.io.*;
import com.openmason.engine.format.sbui.*;
import com.openmason.engine.format.spi.*;
import com.openmason.engine.ui.assets.*;
import com.openmason.engine.ui.assets.edit.*;
import com.openmason.engine.ui.assets.export.*;
import com.openmason.engine.ui.assets.live.*;

import java.io.IOException;
import java.lang.reflect.RecordComponent;
import java.nio.charset.*;
import java.nio.file.*;
import java.util.*;

/** Records what the Java asset code did: java AssetsRecorder <out.json> <test resources> <game fixtures>. */
public class AssetsRecorder {
    static final byte[] CONTAINER = "SBT!".getBytes(StandardCharsets.US_ASCII);
    static final Map<String, Integer> interned = new LinkedHashMap<>();
    static final List<String> cases = new ArrayList<>();
    static final Map<String, Integer> counts = new TreeMap<>();
    static Path tmp;

    // ── JSON of records ──
    static String intern(String json) { return "\"@" + interned.computeIfAbsent(json, k -> interned.size()) + "\""; }

    static String str(String s) {
        StringBuilder b = new StringBuilder("\"");
        for (char c : s.toCharArray()) {
            switch (c) {
                case '"' -> b.append("\\\""); case '\\' -> b.append("\\\\"); case '\n' -> b.append("\\n"); case '\t' -> b.append("\\t"); case '\r' -> b.append("\\r");
                default -> { if (c < 0x20) b.append(String.format("\\u%04x", (int) c)); else b.append(c); }
            }
        }
        return b.append('"').toString();
    }

    static String bytes(byte[] b) {
        boolean text = true;
        for (byte x : b) if (x < 0x20 && x != '\n' && x != '\t' && x != '\r') { text = false; break; }
        String j = text ? str(new String(b, StandardCharsets.UTF_8)) : "\"=" + Base64.getEncoder().encodeToString(b) + "\"";
        return j.length() > 60 ? intern(j) : j;
    }

    static String json(Object v) {
        try {
            return switch (v) {
                case null -> "null";
                case Raw r -> r.json;
                case UiValue.Null n -> "null";
                case UiValue.Bool b -> String.valueOf(b.value());
                case UiValue.Num n -> num(n.value());
                case UiValue.Str s -> json(s.value());
                case UiValue.Arr a -> json(a.items());
                case UiValue.Obj o -> json(o.fields());
                case String s -> s.length() > 48 ? intern(str(s)) : str(s);
                case Boolean b -> b.toString();
                case Number n -> num(n.doubleValue());
                case UiBytes b -> bytes(b.toArray());
                case SchemaVersion s -> str(s.toString());
                case WireEnum e -> str(e.wire());
                case Enum<?> e -> str(e.name());
                case UiDiagnostic d -> json(List.of(d.severity(), d.code(), d.entry(), d.pointer(), d.message()));
                case Collection<?> c -> { StringJoiner j = new StringJoiner(",", "[", "]"); for (Object o : c) j.add(json(o)); yield j.toString(); }
                case Map<?, ?> m -> { StringJoiner j = new StringJoiner(",", "{", "}"); for (var e : m.entrySet()) j.add(str((String) e.getKey()) + ":" + json(e.getValue())); yield j.toString(); }
                case Record r -> {
                    StringJoiner j = new StringJoiner(",", "{", "}");
                    for (RecordComponent c : r.getClass().getRecordComponents()) {
                        c.getAccessor().setAccessible(true);
                        Object x = c.getAccessor().invoke(r);
                        String name = c.getName();
                        if (x == null || (x instanceof Collection<?> k && k.isEmpty()) || (x instanceof Map<?, ?> k && k.isEmpty())) continue;
                        if (name.equals("unknown")) { for (var e : ((Map<?, ?>) x).entrySet()) j.add(str((String) e.getKey()) + ":" + json(e.getValue())); continue; }
                        if (r instanceof UiDependency && (x.equals(false) || x.equals(0L))) continue;
                        if (name.equals("defaultValue")) name = "default";
                        else if (r instanceof UiManifest || r instanceof SbuiManifest) { if (name.equals("requiredFeatures") || name.equals("features")) name = "requires"; }
                        if (r instanceof UiDependencies && name.equals("entries")) name = "dependencies";
                        j.add(str(name) + ":" + json(x));
                    }
                    yield r instanceof UiDependency || r instanceof UiNode || r instanceof UiStyleSheet || r instanceof OmuiArchive ? intern(j.toString()) : j.toString();
                }
                default -> throw new IllegalArgumentException(v.getClass().toString());
            };
        } catch (ReflectiveOperationException e) { throw new IllegalStateException(e); }
    }
    static String num(double d) { return d == Math.rint(d) && Math.abs(d) < 1e15 ? String.valueOf((long) d) : String.valueOf(d); }
    record Raw(String json) {}
    static Map<String, Object> obj(Object... kv) {
        Map<String, Object> m = new LinkedHashMap<>();
        for (int i = 0; i < kv.length; i += 2) if (kv[i + 1] != null) m.put((String) kv[i], kv[i + 1]);
        return m;
    }

    // ── sources ──
    static final class Src {
        String folder, prefix, pack; // folder: a project's
        final Map<String, UiBytes> files = new TreeMap<>();
        final Set<String> broken = new TreeSet<>();
        ProjectFolder disk;
        static Src project() { Src s = new Src(); s.folder = "UI/"; return s; }
        static Src mounted(String pack, String prefix) { Src s = new Src(); s.pack = pack; s.prefix = prefix; return s; }
        AssetSource open() throws IOException {
            if (folder != null) {
                disk = new ProjectFolder(Files.createTempDirectory(tmp, "p"));
                for (var f : files.entrySet()) disk.write(f.getKey(), f.getValue());
                return new ProjectAssetSource(disk, folder);
            }
            ResourceOpener o = p -> { if (broken.contains(p)) throw new IOException("disk error at " + p); return files.get(p); };
            return pack == null ? MountedAssetSource.packaged(prefix, o) : MountedAssetSource.pack(pack, o);
        }
        Object json() { return folder != null ? obj("folder", folder, "files", files) : obj("prefix", prefix, "pack", pack, "files", files, "broken", broken.isEmpty() ? null : broken); }
    }
    static List<AssetSource> open(List<Src> w) throws IOException { List<AssetSource> out = new ArrayList<>(); for (Src s : w) out.add(s.open()); return out; }
    static Object world(List<Src> w) { return new Raw(intern(json(w.stream().map(Src::json).toList()))); }

    // ── recording ──
    interface Act { Object run() throws Exception; }
    static void add(String op, Map<String, Object> args, Act act) throws Exception {
        Object expect = null, refused = null;
        try {
            expect = act.run();
        } catch (UiFormatException e) {
            refused = obj("what", e.getMessage().replaceFirst("(?s): (ERROR|WARNING|INFO) .*", ""), "findings", e.diagnostics());
        } catch (IllegalArgumentException | NullPointerException e) {
            System.err.println("skipped " + op + ": " + e); // not something the format layer lets through
            counts.merge("skipped " + op, 1, Integer::sum);
            return;
        }
        Map<String, Object> c = new LinkedHashMap<>();
        c.put("op", op);
        c.putAll(args);
        if (refused != null) c.put("refused", refused); else c.put("expect", expect == null ? UiValue.NULL : expect);
        cases.add(json(c));
        counts.merge(op + (refused != null ? " refused" : ""), 1, Integer::sum);
    }

    static Object asset(ResolvedAsset a) { return List.of(a.id(), a.kind(), a.sha256(), a.origin(), a.source(), a.location()); }
    static Object assets(Map<String, ResolvedAsset> m) { Map<String, Object> o = new TreeMap<>(); m.forEach((k, v) -> o.put(k, asset(v))); return o; }
    static String sha(OmuiArchive a) throws IOException { return UiBytes.sha256(OmuiWriter.write(a)); }

    static Object edit(AssetEdit e) throws IOException {
        return obj("label", e.label(), "rows", e.after().dependencies().entries(), "sha256", sha(e.after()), "changes", e.changesDocument(), "writes", e.writes(), "diagnostics", e.diagnostics());
    }
    static Object plan(ExportPlan p) {
        Map<String, Object> origins = new TreeMap<>();
        for (PlanItem i : p.items()) if (i.origin() != null) origins.put(i.id(), i.origin());
        Map<String, String> collected = new TreeMap<>();
        p.collected().forEach((k, v) -> collected.put(k, v.sha256()));
        return obj("report", CanonicalJson.parse(ExportReport.json(p).toArray(), "", new UiDiagnostics()), "origins", origins, "collected", collected.keySet(), "packs", new TreeMap<>(p.packs()));
    }

    /** Everything about one document in one world. */
    static void document(OmuiArchive doc, List<Src> w, Random r, boolean edits) throws Exception {
        List<String> ids = doc.dependencies().entries().stream().map(UiDependency::id).toList();
        List<AssetSource> s = open(w);
        Object d = doc, world = world(w);
        add("resolve", obj("doc", d, "world", world), () -> { Resolution x = AssetResolver.forDocument(doc, s).resolveAll(); return obj("assets", assets(x.assets()), "diagnostics", x.diagnostics()); });
        add("strict", obj("doc", d, "world", world), () -> {
            UiDiagnostics x = new UiDiagnostics(); Map<String, ResolvedAsset> m = new TreeMap<>(); Map<String, Object> all = new TreeMap<>();
            AssetResolver v = AssetResolver.forDocument(doc, s);
            for (String id : new TreeSet<>(ids)) { ResolvedAsset a = v.resolveOne(id, x); if (a != null) m.put(id, a); all.put(id, v.candidates(id).stream().map(AssetsRecorder::asset).toList()); }
            return obj("assets", assets(m), "diagnostics", x.list(), "candidates", all);
        });
        add("references", obj("doc", d), () -> {
            Map<String, Object> closures = new TreeMap<>(), reach = new TreeMap<>(), scripts = new TreeMap<>();
            for (String id : ids) { closures.put(id, DependencyRefs.closure(doc, id)); reach.put(id, DependencyRefs.reachable(doc, List.of(id))); scripts.put(id, DependencyRefs.scriptsMentioning(doc, Set.of(id))); }
            return obj("referenced", DependencyRefs.referenced(doc), "sprites", DependencyRefs.spriteRefs(doc).stream().map(Object::toString).toList(), "closures", closures, "reachable", reach, "scripts", scripts);
        });
        for (ExportMode mode : ExportMode.values()) {
            Map<String, String> packs = new TreeMap<>();
            for (String id : ids) if (r.nextInt(4) == 0) packs.put(id, "t:pack");
            if (r.nextInt(12) == 0) packs.put("t:nowhere", "t:pack");
            ExportPlanner.Request q = new ExportPlanner.Request(mode, packs);
            Object request = obj("mode", mode, "packs", packs);
            boolean export = false;
            try { export = !ExportPlanner.plan(doc, s, q).blocked(); } catch (RuntimeException e) { }
            add("plan", obj("doc", d, "world", world, "request", request), () -> plan(ExportPlanner.plan(doc, s, q)));
            String assetId = r.nextInt(3) == 0 ? "t:ui/exported" : null;
            if (!export && r.nextInt(5) != 0) continue;
            SbuiArchive[] sbui = new SbuiArchive[1];
            Object args = obj("doc", d, "world", world, "request", request, "assetId", assetId);
            add("export", (Map<String, Object>) args, () -> {
                UiExportService.Result x = UiExportService.export(doc, s, q, assetId, List.of());
                sbui[0] = x.sbui();
                return obj("sha256", UiBytes.sha256(SbuiWriter.write(x.sbui())), "diagnostics", x.diagnostics());
            });
            if (sbui[0] == null) continue;
            // what a game with only some of it finds, and a project it is imported into
            List<Src> game = new ArrayList<>();
            for (Src x : w) if (x.folder == null && r.nextInt(3) != 0) game.add(x);
            List<AssetSource> gs = open(game);
            add("resolve", obj("export", args, "world", world(game)), () -> { Resolution x = AssetResolver.forExport(sbui[0], gs).resolveAll(); return obj("assets", assets(x.assets()), "diagnostics", x.diagnostics()); });
            for (int k = 0; k < 2 && edits; k++) {
                Src target = Src.project();
                if (k == 1) {
                    for (UiDependency row : doc.dependencies().entries()) {
                        if (r.nextBoolean()) continue;
                        UiBytes same = sbui[0].manifest().dependencies().stream().filter(x -> x.id().equals(row.id()) && x.location() == SbuiManifest.Location.SBUI).map(x -> sbui[0].assets().get(x.entry())).findFirst().orElse(UiBytes.utf8("mine"));
                        String at = row.sourceHint() != null && EntryPaths.problem(row.sourceHint()) == null && r.nextBoolean() ? row.sourceHint() : "UI/" + AssetKinds.fileName(row.id(), row.kind(), null);
                        try { put(target.files, at, r.nextInt(3) == 0 ? same : UiBytes.utf8("mine " + row.id())); } catch (IllegalStateException e) { }
                        if (r.nextInt(3) == 0) put(target.files, "UI/" + AssetKinds.fileName(row.id() + "-imported", row.kind(), row.sourceHint()), r.nextBoolean() ? same : UiBytes.utf8("theirs"));
                    }
                    if (r.nextInt(3) == 0) put(target.files, "UI/" + AssetKinds.fileName(doc.manifest().documentId(), Kind.COMPONENT, null), UiBytes.utf8("old"));
                }
                ProjectAssetSource p = (ProjectAssetSource) target.open();
                add("import", obj("export", args, "world", world(List.of(target))), () -> { SbuiProjectImport.Result x = SbuiProjectImport.importIntoProject(sbui[0], p); return obj("edit", edit(x.edit()), "before", sha(x.edit().before()), "remapped", new TreeMap<>(x.remapped())); });
            }
        }
        if (!edits || ids.isEmpty()) return;
        ProjectAssetSource p = null; Src ps = null;
        for (int i = 0; i < w.size(); i++) if (s.get(i) instanceof ProjectAssetSource x) { p = x; ps = w.get(i); }
        for (int k = 0; k < 3; k++) {
            String id = r.nextInt(20) == 0 ? "t:nowhere" : ids.get(r.nextInt(ids.size()));
            UiDependency row = doc.dependencies().find(id);
            add("embed", obj("doc", d, "world", world, "id", id), () -> edit(EmbedOperations.embed(doc, id, s)));
            if (row == null || row.mode() == Mode.EMBEDDED || r.nextInt(8) == 0) add("refresh", obj("doc", d, "world", world, "id", id), () -> edit(EmbedOperations.refresh(doc, id, s)));
            ProjectAssetSource project = p;
            if (p != null && (row == null || row.mode() == Mode.EMBEDDED || r.nextInt(8) == 0)) for (CollisionPolicy c : CollisionPolicy.values()) {
                Object pw = world(List.of(ps));
                add("extract", obj("doc", d, "world", pw, "id", id, "policy", c), () -> edit(ExtractOperations.extractToProject(doc, id, project, c)));
            }
            if (p != null && (row == null || row.mode() == Mode.SHARED || r.nextInt(8) == 0)) {
                List<String> paths = new ArrayList<>(ps.files.keySet());
                String path = paths.isEmpty() || r.nextInt(5) == 0 ? List.of("gone.omt", "../up.omt", "a//b", "", "UI/con.txt").get(r.nextInt(5)) : paths.get(r.nextInt(paths.size()));
                add("relink", obj("doc", d, "world", world(List.of(ps)), "id", id, "path", path), () -> edit(RelinkOperations.relink(doc, id, path, project)));
            }
            String to = r.nextInt(6) == 0 ? "Not An Id" : r.nextInt(6) == 0 ? ids.getFirst() : "t:zz/renamed_" + k;
            add("rename", obj("doc", d, "id", id, "to", to), () -> edit(RelinkOperations.rename(doc, id, to)));
        }
    }

    /** Refuses a file where a folder is, and the other way round. */
    static void put(Map<String, UiBytes> files, String path, UiBytes b) {
        for (String f : files.keySet()) if (!f.equals(path) && (f.startsWith(path + "/") || path.startsWith(f + "/"))) throw new IllegalStateException();
        files.put(path, b);
    }

    // ── random documents ──
    static final class Make {
        final Random r; final List<UiBytes> textures = new ArrayList<>(), images = new ArrayList<>(), sheets = new ArrayList<>(), components = new ArrayList<>();
        final List<String> componentIds = new ArrayList<>();
        Make(Random r) throws Exception {
            this.r = r;
            for (int n : new int[]{4, 8, 12}) { images.add(UiBytes.copyOf(SpriteFixtures.png(n, n, (x, y) -> 0xFF000000 | x * 9))); textures.add(UiBytes.copyOf(SpriteFixtures.omt(n, n, new SpriteFixtures.Layer("a", true, 1, SpriteFixtures.png(n, n, (x, y) -> 0xFFFFFFFF))))); }
            textures.add(container(textures.get(1).toArray())); textures.add(UiBytes.utf8("no texture")); textures.add(container(new byte[]{1, 2}));
            for (String tex : List.of("t:ui/texture0", "t:ui/image0")) for (int size : new int[]{8, 12}) {
                UiSpriteSheet.Sprite panel = UiSpriteSheet.Sprite.of("panel", 0, 0, size, size).withSlice(new UiSpriteSheet.Slice(3, 3, 3, 3), UiSpriteSheet.Fill.STRETCH, UiSpriteSheet.Fill.STRETCH);
                sheets.add(UiBytes.copyOf(SpriteSheetCodec.write(new UiSpriteSheet(tex, size, size, List.of(panel, UiSpriteSheet.Sprite.of("dot", 1, 1, 3, 3), UiSpriteSheet.Sprite.of("far", size - 2, 0, 2, 2)), List.of(new UiSpriteSheet.Skin("button", "panel", "far", null, null, null, Map.of())), Map.of()))));
            }
            sheets.add(UiBytes.utf8("{\"format\":\"omui-sprites\",\"version\":1,\"texture\":\"nope\",\"width\":0,\"height\":4}"));
            sheets.add(UiBytes.utf8("[]"));
        }
        static UiBytes container(byte[] b) { byte[] o = Arrays.copyOf(CONTAINER, 4 + b.length); System.arraycopy(b, 0, o, 4, b.length); return UiBytes.copyOf(o); }
        <T> T any(List<T> l) { return l.get(r.nextInt(l.size())); }
        boolean in(int n) { return r.nextInt(n) == 0; }

        UiBytes content(Kind k, String id) {
            return switch (k) {
                case TEXTURE -> in(4) ? any(textures) : textures.get(r.nextInt(3));
                case IMAGE -> in(6) ? any(textures) : any(images);
                case SPRITES -> in(8) ? any(sheets) : sheets.get(r.nextInt(4));
                case COMPONENT -> components.isEmpty() || in(10) ? UiBytes.utf8("no component") : any(components);
                case STYLESHEET -> UiBytes.utf8("{\"id\":\"s" + r.nextInt(3) + "\"}");
                case SCRIPT -> UiBytes.utf8("return " + r.nextInt(3));
                default -> UiBytes.utf8(k.wire() + " " + r.nextInt(3));
            };
        }

        record Doc(OmuiArchive doc, List<Src> world) {}

        Doc doc(String id, boolean component, int rows, boolean odd) {
            Src project = Src.project(), shared = Src.mounted(null, "ui/shared/"), pack = Src.mounted("t:pack", "");
            List<UiDependency> table = new ArrayList<>(); Map<String, UiBytes> assets = new LinkedHashMap<>();
            Map<String, Kind> kinds = new TreeMap<>();
            for (int i = 0; i < rows; i++) {
                Kind k = in(3) ? any(List.of(Kind.SPRITES, Kind.TEXTURE)) : any(List.of(Kind.values()));
                String name = "t:ui/" + k.wire() + r.nextInt(4);
                if (in(15)) name = "t:ui/texture0" + any(List.of(".omt/inner", ".omt", "/deep"));
                if (k == Kind.COMPONENT && in(12)) name = "t:ui/screen"; // the document itself
                kinds.putIfAbsent(name, k);
            }
            if (kinds.containsValue(Kind.SPRITES) && !in(6)) kinds.putIfAbsent(in(3) ? "t:ui/image0" : "t:ui/texture0", in(3) ? Kind.IMAGE : Kind.TEXTURE);
            if (kinds.values().stream().noneMatch(k -> k == Kind.IMAGE || k == Kind.TEXTURE || k == Kind.SPRITES)) kinds.put("t:ui/image3", Kind.IMAGE);
            List<String> ids = new ArrayList<>(kinds.keySet());
            for (var e : kinds.entrySet()) {
                String rid = e.getKey(); Kind k = e.getValue(); UiBytes b = content(k, rid);
                boolean embedded = in(3), optional = in(3);
                String hint = switch (r.nextInt(odd ? 9 : 8)) {
                    case 0, 1, 2 -> "art/" + rid.replace(':', '/') + any(AssetKinds.extensions(k));
                    case 3 -> "UI/hinted/" + rid.substring(5) + any(AssetKinds.extensions(k));
                    case 4 -> "gone/" + rid.substring(5) + (in(2) ? ".v2" : "");
                    case 8 -> any(List.of("../x.png", "/abs", "a/./b", "nul.omt"));
                    default -> null;
                };
                List<String> requires = new ArrayList<>();
                if (k == Kind.SPRITES) { for (String t : ids) if (kinds.get(t) == Kind.TEXTURE || kinds.get(t) == Kind.IMAGE) { if (!in(6)) requires.add(t); if (!in(5)) break; } }
                else if (in(3)) for (String t : ids) if (t.compareTo(rid) > 0 && in(3) || odd && in(20)) requires.add(t);
                String fallback = null;
                if (optional && !in(3)) { List<String> f = ids.stream().filter(x -> !x.equals(rid) && (odd || kinds.get(x) == k)).toList(); if (!f.isEmpty()) fallback = any(f); }
                String license = (k == Kind.FONT || k == Kind.SOUND) && !in(4) || in(8) ? "OFL-1.1" : null;
                String recorded = in(6) && !embedded || odd && in(12) ? content(k, rid).sha256() : b.sha256();
                String entry = null;
                if (embedded) {
                    entry = in(4) && !assets.isEmpty() && odd ? assets.keySet().iterator().next() : "assets/" + (in(3) ? rid.replace(':', '/') : "x/" + rid.substring(5)) + any(AssetKinds.extensions(k));
                    try { if (!(odd && in(10))) put(assets, entry, b); } catch (IllegalStateException x) { entry = "assets/other" + assets.size(); assets.put(entry, b); }
                }
                table.add(new UiDependency(rid, k, in(6) ? "1.0" : null, recorded, b.size(), embedded ? Mode.EMBEDDED : Mode.SHARED, entry, hint, requires, optional, fallback, license, in(9) ? Map.of("note", UiValue.of(rid)) : Map.of()));
                UiBytes first = in(5) ? content(k, rid) : b;
                boolean usable = hint != null && EntryPaths.problem(hint) == null && !hint.startsWith("gone");
                try {
                    if (!in(5)) put(project.files, usable && !in(4) ? hint : "UI/" + any(AssetKinds.candidates(rid, k)), first);
                    if (in(3)) put(shared.files, "ui/shared/" + any(AssetKinds.candidates(rid, k)), in(2) ? b : content(k, rid));
                    if (in(4)) put(pack.files, any(AssetKinds.candidates(rid, k)), in(2) ? b : content(k, rid));
                } catch (IllegalStateException clash) { }
                if (in(25)) shared.broken.add("ui/shared/" + AssetKinds.candidates(rid, k).getFirst());
                if (in(25)) put2(assets, "assets/" + rid.replace(':', '/') + AssetKinds.extensions(k).getFirst(), UiBytes.utf8("orphan"));
            }
            List<Src> world = new ArrayList<>(List.of(project));
            if (!in(4)) world.add(shared);
            if (!in(3)) world.add(pack);
            if (in(6)) Collections.reverse(world);
            if (in(12)) world.clear();

            // ── what uses them ──
            List<String> refs = new ArrayList<>();
            for (var e : kinds.entrySet()) switch (e.getValue()) {
                case TEXTURE, IMAGE -> refs.add(e.getKey());
                case SPRITES -> { for (String n : List.of("panel", "dot", "far", "button")) refs.add(e.getKey() + "#" + n); if (in(5)) refs.add(e.getKey() + "#nope"); }
                default -> { }
            }
            if (refs.isEmpty()) refs.add("plain");
            List<UiNode> kids = new ArrayList<>();
            List<String> comps = ids.stream().filter(x -> kinds.get(x) == Kind.COMPONENT).toList();
            for (int i = 0; i < 1 + r.nextInt(4); i++) {
                String ref = any(refs);
                if (!comps.isEmpty() && in(2)) {
                    Map<String, List<UiNode>> slots = in(3) ? Map.of("icon", List.of(new UiNode("s" + i, null, "Image", 1, List.of(), Map.of("source", UiValue.of(any(refs))), Map.of(), null, List.of(), null, List.of(), Map.of()))) : Map.of();
                    kids.add(new UiNode("n" + i, null, UiNode.INSTANCE_TYPE, 1, List.of(), Map.of(), Map.of(), null, List.of(), new UiNode.ComponentInstance(any(comps), in(2) ? Map.of("icon", UiValue.of(ref)) : Map.of(),
                            in(3) ? List.of(new UiNode.InstanceOverride("root", Map.of("text", UiValue.of(ref)), Map.of("background-image", UiValue.of(any(refs))), List.of(), List.of(), Map.of())) : List.of(), slots, Map.of()), List.of(), Map.of()));
                } else {
                    kids.add(new UiNode("n" + i, null, "Image", 1, List.of(), Map.of("source", UiValue.of(ref)), in(2) ? Map.of("background-image", UiValue.of(any(refs))) : Map.of(), null, List.of(), null, List.of(), in(6) ? Map.of("extra", UiValue.of(ref)) : Map.of()));
                }
            }
            if (in(3)) kids.add(new UiNode("list", null, "t:List", 1, List.of(), Map.of("items", new UiValue.Arr(List.of(UiValue.of(any(refs)), new UiValue.Obj(Map.of("icon", UiValue.of(any(refs))))))), Map.of(), null, List.of(), null, List.of(), Map.of()));
            UiNode root = new UiNode("root", null, "Box", 1, List.of(), Map.of(), Map.of(), null, List.of(), null, kids, Map.of());
            List<String> styles = new ArrayList<>(ids.stream().filter(x -> kinds.get(x) == Kind.STYLESHEET && in(2)).toList());
            String behind = ids.stream().filter(x -> kinds.get(x) == Kind.SCRIPT).findFirst().filter(x -> in(2)).orElse(null);
            UiDocument.ComponentDef def = component ? new UiDocument.ComponentDef(List.of(new UiDocument.Param("icon", ValueType.ASSET, UiValue.of(any(refs)), Map.of())), List.of(new UiDocument.EventDef("picked", List.of(new UiDocument.Param("what", ValueType.STRING, UiValue.of(any(refs)), Map.of())), Map.of())), List.of(new UiDocument.Slot("icon", "root", Map.of())), Map.of()) : null;
            boolean sheet = in(2);
            if (sheet) styles.add("main");
            UiManifest m = UiManifest.create(id, component ? UiManifest.DocumentKind.COMPONENT : UiManifest.DocumentKind.SCREEN, "");
            List<HostRequirement> apis = new ArrayList<>(), providers = new ArrayList<>();
            for (int i = 0; i < r.nextInt(3); i++) apis.add(new HostRequirement("t:api" + i, 1 + r.nextInt(3), in(2), Map.of()));
            if (in(3)) providers.add(new HostRequirement("t:provider", 1 + r.nextInt(2)));
            m = new UiManifest(m.schemaVersion(), id, m.kind(), "", m.uiApi(), m.layoutSemantics(), List.of(), apis, providers, Map.of());
            OmuiArchive doc = OmuiArchive.of(m, new UiDocument(root, styles, behind, def, Map.of()));
            if (sheet) doc = doc.withStyle(new UiStyleSheet("main", Map.of("--icon", UiValue.of(any(refs))), List.of(), List.of(new UiStyleSheet.StyleRule(".a", Map.of("background-image", UiValue.of(any(refs))), List.of(), Map.of())), Map.of()));
            if (in(3)) doc = doc.withGraph(new UiGraph("g", List.of(new UiGraph.GraphVariable("v", ValueType.STRING, UiValue.of(any(refs)), Map.of())), List.of(new UiGraph.GraphNode("a", "ui:element.set_prop", 1, 0, 0, Map.of("value", UiValue.of(any(refs))), Map.of("target", UiValue.of("n0")), Map.of())), List.of(), List.of(), Map.of()));
            if (in(3)) doc = doc.withAnimation(new UiAnimationClip("c", 1, UiAnimationClip.LoopMode.ONCE, List.of(new UiAnimationClip.AnimTrack("root", "style:background-image", List.of(new UiAnimationClip.AnimKey(0, UiValue.of(any(refs)), UiEasing.LINEAR, Map.of())), Map.of())), List.of(), Map.of()));
            if (in(3)) doc = doc.withScript("local", "-- uses " + any(ids.isEmpty() ? List.of("none") : ids) + "\nreturn {}\n");
            for (var a : assets.entrySet()) doc = doc.withAsset(a.getKey(), a.getValue());
            doc = doc.withDependencies(new UiDependencies(table, in(9) ? Map.of("tableNote", UiValue.of(1)) : Map.of()));
            if (!DependencyRefs.spriteRefs(doc).isEmpty() && !in(12)) doc = com.openmason.engine.ui.runtime.UiDocs.declare(doc, List.of(UiFeatures.SPRITES));
            return new Doc(doc, world);
        }
        static void put2(Map<String, UiBytes> m, String k, UiBytes v) { try { if (!m.containsKey(k)) put(m, k, v); } catch (IllegalStateException e) { } }

        /** Fills the pool with components that can be read, some of them inside others. */
        void pool(int n) {
            for (int tries = 0; components.size() < n && tries < 4000; tries++) {
                Doc c = doc("t:ui/component" + r.nextInt(4), true, r.nextInt(4), false);
                try { byte[] b = OmuiWriter.write(c.doc); OmuiReader.read(b); components.add(UiBytes.copyOf(b)); } catch (Exception e) { }
            }
        }
    }

    // ── live index ──
    static void live(Make make) throws Exception {
        for (int k = 0; k < 12; k++) {
            LiveAssets live = new LiveAssets();
            ProjectAssetSource p = make.in(6) ? null : new ProjectAssetSource(new ProjectFolder(tmp), "UI/");
            List<Object> docs = new ArrayList<>(), steps = new ArrayList<>();
            Set<String> paths = new TreeSet<>(List.of("nothing.png")), ids = new TreeSet<>(List.of("t:nothing"));
            for (int i = 0; i < 6; i++) {
                OmuiArchive d = make.doc(i < 3 ? "t:ui/component" + i : "t:ui/s" + make.r.nextInt(4), i < 3, 5, make.in(3)).doc;
                live.track(d, p); docs.add(d);
                for (UiDependency row : d.dependencies().entries()) { ids.add(row.id()); if (row.sourceHint() != null) paths.add(row.sourceHint()); paths.add("UI/" + AssetKinds.candidates(row.id(), row.kind()).getLast()); }
            }
            String gone = make.in(2) ? "t:ui/component1" : null;
            if (gone != null) live.untrack(gone);
            Map<String, Object> byId = new TreeMap<>(), byPath = new TreeMap<>();
            for (String id : ids) byId.put(id, live.assetChanged(id));
            for (String path : paths) byPath.put(path, live.projectFileChanged(path));
            add("live", obj("docs", docs, "project", p != null, "untrack", gone), () -> obj("assets", byId, "files", byPath));
        }
    }

    // ── writes ──
    static void writes(Random r) throws Exception {
        for (int k = 0; k < 40; k++) {
            Src before = Src.project(), after = Src.project();
            for (String f : List.of("a.png", "UI/b.png", "UI/deep/c.png", "d.png")) if (r.nextBoolean()) before.files.put(f, UiBytes.utf8("old " + f + r.nextInt(2)));
            List<ProjectWrite> ws = new ArrayList<>();
            Map<String, UiBytes> now = new HashMap<>(before.files);
            for (int i = 0; i < 1 + r.nextInt(4); i++) {
                String f = List.of("a.png", "UI/b.png", "UI/deep/c.png", "d.png", "UI/new/e.png", "../out.png").get(r.nextInt(k % 5 == 0 ? 6 : 5));
                UiBytes prev = r.nextInt(9) == 0 ? UiBytes.utf8("something else") : now.get(f), next = r.nextInt(5) == 0 ? null : UiBytes.utf8("new " + r.nextInt(3));
                ws.add(new ProjectWrite(f, prev, next));
                if (next == null) now.remove(f); else now.put(f, next);
            }
            boolean undo = r.nextInt(3) == 0;
            if (undo) for (ProjectWrite w : ws) if (w.next() == null) before.files.remove(w.path()); else if (r.nextInt(6) != 0 && !w.path().startsWith("..")) before.files.put(w.path(), w.next());
            before.open();
            AssetEdit e = new AssetEdit("x", UiSamples.stoneButton(), UiSamples.stoneButton(), ws, List.of());
            String failed = null;
            try { if (undo) e.undo(before.disk); else e.apply(before.disk); } catch (IOException x) { failed = x.getMessage(); }
            try (var all = Files.walk(before.disk.root())) { for (Path f : all.filter(Files::isRegularFile).toList()) after.files.put(before.disk.relativize(f), UiBytes.copyOf(Files.readAllBytes(f))); }
            String why = failed;
            add("writes", obj("world", world(List.of(before)), "writes", ws, "undo", undo), () -> obj("failed", why, "files", after.files));
        }
    }

    // ── textures, names, bindings ──
    static byte[] zip(String manifest, String... files) throws IOException {
        var out = new java.io.ByteArrayOutputStream();
        try (var z = new java.util.zip.ZipOutputStream(out)) {
            if (manifest != null) { z.putNextEntry(new java.util.zip.ZipEntry("manifest.json")); z.write(manifest.getBytes(StandardCharsets.UTF_8)); z.closeEntry(); }
            for (String f : files) { z.putNextEntry(new java.util.zip.ZipEntry(f)); if (!f.startsWith("empty")) z.write(1); z.closeEntry(); }
        }
        return out.toByteArray();
    }
    static void textures(Make make) throws Exception {
        List<UiBytes> all = new ArrayList<>(make.textures);
        all.addAll(make.images);
        byte[] png = make.images.getFirst().toArray();
        all.add(UiBytes.copyOf(Arrays.copyOf(png, 20))); byte[] zero = png.clone(); zero[19] = 0; all.add(UiBytes.copyOf(zero)); byte[] negative = png.clone(); negative[16] = (byte) 0x80; all.add(UiBytes.copyOf(negative));
        String layer = "{\"name\":\"a\",\"visible\":true,\"opacity\":%s,\"dataFile\":\"%s\"}", canvas = "\"canvasSize\":{\"width\":%s,\"height\":%s}";
        all.add(UiBytes.copyOf(zip("{" + canvas.formatted(3, 5) + ",\"layers\":[" + layer.formatted(1, "l.png") + "]}", "l.png")));
        all.add(UiBytes.copyOf(zip("{" + canvas.formatted(3, 5) + ",\"layers\":[" + layer.formatted(0.5, "l.png") + "," + layer.formatted(1, "m.png") + "],\"activeLayerIndex\":9}", "l.png", "m.png", "more.txt")));
        all.add(UiBytes.copyOf(zip("{" + canvas.formatted(3, 5) + ",\"layers\":[" + layer.formatted(1, "l.png") + "," + layer.formatted(1, "l.png") + "]}", "l.png")));
        all.add(UiBytes.copyOf(zip("{" + canvas.formatted(3, 5) + ",\"layers\":[" + layer.formatted(1, "l.png") + "]}")));
        all.add(UiBytes.copyOf(zip("{" + canvas.formatted(3, 5) + ",\"layers\":[" + layer.formatted(1, "empty.png") + "]}", "empty.png")));
        all.add(UiBytes.copyOf(zip("{" + canvas.formatted(3, 5) + ",\"layers\":[" + layer.formatted(1.5, "l.png") + "]}", "l.png")));
        all.add(UiBytes.copyOf(zip("{" + canvas.formatted(0, 5) + ",\"layers\":[" + layer.formatted(1, "l.png") + "]}", "l.png")));
        all.add(UiBytes.copyOf(zip("{" + canvas.formatted(3, 5) + ",\"layers\":[]}", "l.png")));
        all.add(UiBytes.copyOf(zip("{\"layers\":[" + layer.formatted(1, "l.png") + "]}", "l.png")));
        all.add(UiBytes.copyOf(zip("[]"))); all.add(UiBytes.copyOf(zip(null, "l.png"))); all.add(UiBytes.copyOf(zip("{oops", "l.png"))); all.add(UiBytes.copyOf(new byte[0]));
        for (UiBytes b : all) add("texture", obj("bytes", b), () -> { int[] s = TextureSizes.of(b.toArray()); return s == null ? null : List.of(s[0], s[1]); });
        for (Kind k : Kind.values()) {
            Map<String, Object> names = new TreeMap<>();
            for (String hint : new String[]{"", "a/b.png", "x.sbt", "a/x.uss.json", "a.b/plain", "a/.hidden", "f.otf", "f.wav", "v1.sprites.json", "deep/er.v2.omt"}) names.put(hint, AssetKinds.fileName("t:ui/a", k, hint.isEmpty() ? null : hint));
            add("names", obj("kind", k), () -> obj("files", names, "candidates", AssetKinds.candidates("t:ui/a", k)));
        }
    }

    public static void main(String[] args) throws Exception {
        Path resources = Path.of(args[1]), game = Path.of(args[2]);
        tmp = Files.createTempDirectory("assets-gen");
        Formats.register(new TextureDecoder() {
            public String id() { return "test"; }
            public List<String> extensions() { return List.of(".sbt"); }
            public byte[] unwrapOmt(byte[] d) { return d.length >= 4 && Arrays.equals(Arrays.copyOf(d, 4), CONTAINER) ? Arrays.copyOfRange(d, 4, d.length) : null; }
        });
        int documents = Integer.getInteger("docs", 60);
        Random r = new Random(Integer.getInteger("seed", 201));
        Make make = new Make(r);
        make.pool(3);
        make.pool(9);
        textures(make);
        writes(r);
        live(make);

        // the scenarios of the Java tests: the pause menu in its project, and what it lacks or finds twice
        OmuiArchive pause = UiSamples.pauseMenu();
        Src p = Src.project();
        p.files.put("ui/themes/stone.uss.json", UiBytes.copyOf(UiSamples.THEME_BYTES)); p.files.put("ui/scripts/common.lua", UiBytes.copyOf(UiSamples.COMMON_LUA_BYTES)); p.files.put("textures/ui/panel.sbt", UiBytes.copyOf(UiSamples.PANEL_TEXTURE_BYTES));
        Src packaged = Src.mounted(null, "ui/shared/"); packaged.files.put("ui/shared/stonebreak/ui/textures/panel.omt", UiBytes.utf8("packaged panel"));
        document(pause, List.of(p, packaged), r, true);
        Src less = Src.project(); less.files.put("UI/stonebreak/ui/textures/panel.omt", UiBytes.utf8("moved")); less.files.put("ui/components/stone_button.omui", UiBytes.utf8("somebody else's"));
        document(pause, List.of(less), r, true);
        // a chain of fallbacks that is too long, and one that is just short enough
        for (int n : new int[]{17, 18}) {
            List<UiDependency> rows = new ArrayList<>();
            for (int i = 0; i < n; i++) rows.add(new UiDependency("t:ui/c" + (char) ('a' + i), Kind.IMAGE, null, UiBytes.sha256(new byte[0]), 0, Mode.SHARED, null, null, List.of(), true, i + 1 < n ? "t:ui/c" + (char) ('b' + i) : null, null, Map.of()));
            Src last = Src.mounted(null, ""); last.files.put("t/ui/c" + (char) ('a' + n - 1) + ".png", UiBytes.utf8("last"));
            document(UiAssetFixtures.screenUsing("t:ui/s", "t:ui/ca", UiBytes.utf8("x"), null).withDependencies(new UiDependencies(rows, Map.of())), List.of(last), r, false);
        }
        for (int i = 0; i < documents; i++) {
            Make.Doc d = make.doc("t:ui/screen", make.in(4), 1 + r.nextInt(7), i % 4 == 3);
            document(d.doc, d.world, r, true);
        }
        // real documents, read by the test itself
        for (Path root : List.of(resources, game)) try (var all = Files.walk(root)) {
            for (Path f : all.filter(x -> x.toString().endsWith(".omui")).sorted().toList()) {
                OmuiArchive doc;
                try { doc = OmuiReader.read(Files.readAllBytes(f)).archive(); } catch (UiFormatException e) { continue; }
                Object file = (root == resources ? "ui:" : "game:") + root.relativize(f).toString().replace('\\', '/');
                Src shared = Src.mounted(null, "shared/");
                shared.files.clear();
                AssetSource tree = MountedAssetSource.packaged("shared/", ResourceOpener.directory(game));
                List<AssetSource> s = List.of(tree);
                List<String> ids = doc.dependencies().entries().stream().map(UiDependency::id).toList();
                for (ExportMode mode : ExportMode.values()) add("real", obj("file", file, "request", obj("mode", mode)), () -> {
                    ExportPlan plan = ExportPlanner.plan(doc, s, ExportPlanner.Request.of(mode));
                    String sbui = null; List<UiDiagnostic> refused = List.of();
                    try { sbui = UiBytes.sha256(SbuiWriter.write(UiExportService.export(doc, s, ExportPlanner.Request.of(mode), null).sbui())); } catch (UiFormatException e) { refused = e.diagnostics(); }
                    return obj("report", ExportReport.json(plan).sha256(), "sbui", sbui, "refused", refused, "referenced", DependencyRefs.referenced(doc));
                });
                for (String id : ids) add("real-edit", obj("file", file, "id", id), () -> {
                    String embed = null; try { embed = sha(EmbedOperations.embed(doc, id, s).after()); } catch (UiFormatException e) { }
                    return obj("embed", embed, "rename", sha(RelinkOperations.rename(doc, id, "zz:renamed").after()));
                });
            }
        }
        StringBuilder out = new StringBuilder("{\"values\":[\n");
        int i = 0;
        for (String v : interned.keySet()) out.append(i++ == 0 ? "" : ",\n").append(v);
        out.append("\n],\"cases\":[\n").append(String.join(",\n", cases)).append("\n]}\n");
        Files.writeString(Path.of(args[0]), out);
        System.out.println(counts + "\n" + cases.size() + " cases, " + Files.size(Path.of(args[0])) + " bytes");
    }
}
