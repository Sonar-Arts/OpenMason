import com.openmason.engine.format.omui.*;
import com.openmason.engine.format.omui.io.CanonicalJson;
import com.openmason.engine.ui.data.*;
import com.openmason.engine.ui.runtime.UiReferences;
import com.openmason.engine.ui.runtime.style.*;
import com.openmason.engine.ui.script.*;
import java.lang.reflect.*;
import java.nio.charset.StandardCharsets;
import java.nio.file.*;
import java.util.*;
import java.util.concurrent.CompletableFuture;
import java.util.stream.*;

/** Records what the Java checks of OpenMason #201 did before they became native: one JSON object per line. */
public class ChecksRecorder {
    static final Path OM = Path.of(System.getProperty("openmason"));
    static final Path GAME = Path.of(System.getProperty("stonebreak"), "stonebreak-game/src/main/resources/ui");
    static final Random R = new Random(201);
    static final StringBuilder OUT = new StringBuilder();

    static byte[] utf(String s) { return s.getBytes(StandardCharsets.UTF_8); }
    static String hash(String s) { return hash(utf(s)); }
    static String hash(byte[] b) { long h = 0xcbf29ce484222325L; for (byte x : b) { h ^= x & 0xff; h *= 0x100000001b3L; } return String.format("%016x", h); }
    static UiValue v(Object o) {
        return switch (o) {
            case null -> UiValue.NULL;
            case UiValue u -> u;
            case String s -> UiValue.of(s);
            case Boolean b -> UiValue.of((boolean) b);
            case Integer i -> UiValue.of((int) i);
            case Double d -> UiValue.of((double) d);
            case List<?> l -> new UiValue.Arr(l.stream().map(ChecksRecorder::v).toList());
            case Map<?, ?> m -> { Map<String, UiValue> f = new LinkedHashMap<>(); m.forEach((k, x) -> f.put((String) k, v(x))); yield new UiValue.Obj(f); }
            default -> throw new IllegalArgumentException(o.getClass().toString());
        };
    }
    static UiValue sorted(UiValue u) { UiDiagnostics d = new UiDiagnostics(); return CanonicalJson.parse(CanonicalJson.write(u), "x", d); }
    static String json(UiValue u) { return new String(CanonicalJson.write(u), StandardCharsets.UTF_8); }
    static void mini(UiValue u, StringBuilder b) {
        switch (u) {
            case UiValue.Arr a -> { b.append('['); String s = ""; for (UiValue x : a.items()) { b.append(s); mini(x, b); s = ","; } b.append(']'); }
            case UiValue.Obj o -> { b.append('{'); String s = ""; for (var e : new TreeMap<>(o.fields()).entrySet()) { b.append(s); mini(UiValue.of(e.getKey()), b); b.append(':'); mini(e.getValue(), b); s = ","; } b.append('}'); }
            default -> b.append(json(u).strip());
        }
    }
    static void line(Object... kv) {
        Map<String, Object> m = new LinkedHashMap<>();
        for (int i = 0; i < kv.length; i += 2) if (kv[i + 1] != null) m.put((String) kv[i], kv[i + 1]);
        mini(v(m), OUT); OUT.append('\n');
    }
    @SafeVarargs static <T> T pick(T... all) { return all[R.nextInt(all.length)]; }
    static <T> T pick(List<T> all) { return all.get(R.nextInt(all.size())); }
    static Object reflect(Class<?> c, String name, Object self, Class<?>[] types, Object... args) {
        try { Method m = c.getDeclaredMethod(name, types); m.setAccessible(true); return m.invoke(self, args); }
        catch (InvocationTargetException e) { if (e.getCause() instanceof RuntimeException r) throw r; throw new RuntimeException(e); }
        catch (Exception e) { throw new RuntimeException(e); }
    }

    // --- hosts as data ---
    static DataType type(UiValue u) {
        if (u instanceof UiValue.Str s) {
            String t = s.value();
            if (t.equals("any")) return DataType.ANY;
            boolean n = t.endsWith("?");
            DataType d = DataType.of(ValueType.fromWire(n ? t.substring(0, t.length() - 1) : t));
            return n ? d.orNull() : d;
        }
        UiValue.Obj o = (UiValue.Obj) u;
        boolean n = o.get("nullable") instanceof UiValue.Bool b && b.value();
        DataType d;
        if (o.get("item") != null) d = DataType.list(type(o.get("item")), o.get("identity") instanceof UiValue.Str s ? s.value() : null);
        else { Map<String, DataType> f = new LinkedHashMap<>(); ((UiValue.Obj) o.get("fields")).fields().forEach((k, x) -> f.put(k, type(x))); d = DataType.object(f); }
        return n ? d.orNull() : d;
    }
    static UiValue describe(UiHost h) {
        Map<String, Object> roots = new TreeMap<>(), actions = new TreeMap<>();
        for (DataRoot r : h.data().roots()) {
            Map<String, Object> m = new TreeMap<>(Map.of("contract", r.contract().id(), "type", r.source().type().wire()));
            if (r.editable()) m.put("commit", r.edit().commitAction());
            roots.put(r.name(), m);
        }
        for (ActionSpec a : h.actions().specs()) {
            Map<String, Object> m = new TreeMap<>(Map.of("contract", a.contract().id(), "params", a.params().wire(), "result", a.result().wire()));
            if (a.since() != 1) m.put("since", a.since());
            if (a.cancellable()) m.put("cancellable", true);
            if (a.reentrancy() != ActionSpec.Reentrancy.REJECT_WHILE_PENDING) m.put("reentrancy", a.reentrancy() == ActionSpec.Reentrancy.PARALLEL ? "parallel" : "cancel");
            actions.put(a.id(), m);
        }
        return prune(sorted(v(Map.of("uiApi", UiHost.UI_API, "layoutSemantics", List.copyOf(UiHost.LAYOUT_SEMANTICS), "hostApis", new TreeMap<>(h.contracts()), "providers", new TreeMap<>(h.profile().providers()), "roots", roots, "actions", actions))));
    }
    static UiValue prune(UiValue u) { // no "nullable": false, "identity": null
        return switch (u) {
            case UiValue.Obj o -> { Map<String, UiValue> f = new LinkedHashMap<>(); o.fields().forEach((k, x) -> { if (!(k.equals("nullable") && x.equals(UiValue.FALSE)) && !(k.equals("identity") && x instanceof UiValue.Null)) f.put(k, prune(x)); }); yield new UiValue.Obj(f); }
            case UiValue.Arr a -> new UiValue.Arr(a.items().stream().map(ChecksRecorder::prune).toList());
            default -> u;
        };
    }
    static UiHost host(UiValue d) { // what `describe` wrote, with fields in the order of the file
        UiHost h = new UiHost();
        UiValue.Obj o = (UiValue.Obj) d;
        Map<String, UiValue> versions = ((UiValue.Obj) o.get("hostApis")).fields();
        java.util.function.Function<String, HostContract> c = id -> HostContract.of(id, versions.get(id) instanceof UiValue.Num n ? (int) n.value() : 1);
        ((UiValue.Obj) o.get("roots")).fields().forEach((name, x) -> {
            UiValue.Obj r = (UiValue.Obj) x; HostContract hc = c.apply(((UiValue.Str) r.get("contract")).value()); DataType t = type(r.get("type"));
            if (t instanceof DataType.ListOf l && l.identity() != null) h.data().register(name, new DataCollection(l), hc);
            else if (r.get("commit") instanceof UiValue.Str s) h.data().registerEditable(name, new DataCell(t, DataState.MISSING), hc, new EditPolicy(s.value(), null));
            else h.data().register(name, new DataCell(t, DataState.MISSING), hc);
        });
        ((UiValue.Obj) o.get("actions")).fields().forEach((id, x) -> {
            UiValue.Obj a = (UiValue.Obj) x;
            h.actions().register(new ActionSpec(id, c.apply(((UiValue.Str) a.get("contract")).value()), 1, (DataType.Obj) type(a.get("params")), type(a.get("result")), null, false), (p, q) -> null);
        });
        return h;
    }
    static final String[] ROOTS = {"session", "vitals", "slots", "settings", "hud", "a", "b_2", "Crafting"};
    static final String[] FIELDS = {"id", "name", "count", "on", "x", "list", "deep"};
    static final String[] CONTRACTS = {"t:session", "t:player.vitals", "t:hud", "t:x.slots", "u:slots", "u:screen.settings", "t:screen", "t:screen.pause", "u:hud", "u:crafting", "t:crafting"};
    static final String[] ACTIONS = {"t:session.leave", "t:screen.pause.resume", "t:screen.pause", "t:screen.pausex", "u:settings.apply", "u:hud", "x:odd-one", "t:crafting.craft_all"};
    static DataType randomType(int depth) {
        int k = R.nextInt(depth > 2 ? 6 : 9);
        DataType t = k < 6 ? DataType.of(ValueType.values()[k]) : k == 6 ? DataType.ANY : k == 7 ? DataType.list(randomType(depth + 1), pick(null, "id", "id"))
            : DataType.object(Stream.of(FIELDS).filter(f -> R.nextInt(3) > 0).collect(Collectors.toMap(f -> f, f -> randomType(depth + 1), (a, b) -> a, TreeMap::new)));
        return R.nextInt(3) == 0 ? t.orNull() : t;
    }
    static UiValue like(DataType t, int depth) { // a value that mostly fits
        if (R.nextInt(14) == 0) return randomValue(depth);
        return switch (t) {
            case DataType.Obj o -> { Map<String, Object> m = new TreeMap<>(); o.fields().forEach((k, f) -> { if (R.nextInt(8) > 0) m.put(k, like(f, depth + 1)); }); yield v(m); }
            case DataType.ListOf l -> v(IntStream.range(0, R.nextInt(4)).mapToObj(i -> {
                UiValue x = like(l.item(), depth + 1);
                if (l.identity() == null || !(x instanceof UiValue.Obj o)) return x;
                Map<String, UiValue> m = new TreeMap<>(o.fields()); m.put("id", v(R.nextInt(9) == 0 ? 0 : i)); return v(m); }).toList());
            case DataType.Scalar s -> t.nullable() && R.nextInt(4) == 0 ? UiValue.NULL : switch (s.kind()) {
                case BOOL -> v(R.nextBoolean()); case INT -> v(R.nextInt(100) - 20); case NUMBER -> v(R.nextInt(100) / 8.0); case COLOR -> v(pick("#aabbcc", "#AABBCC80", "#abc")); default -> v(pick("one", "two words", "", "caf\u00e9")); };
            default -> randomValue(depth);
        };
    }
    static UiValue randomValue(int depth) {
        return switch (R.nextInt(depth > 3 ? 7 : 9)) {
            case 0 -> UiValue.NULL; case 1 -> v(R.nextBoolean()); case 2 -> v(R.nextInt(50)); case 3 -> v(R.nextInt(400) / 16.0 - 3); case 4 -> v(pick("a", "", "t:session", "\u2014 dash", "int")); case 5 -> v("#102030"); case 6 -> v(1e300);
            case 7 -> v(IntStream.range(0, R.nextInt(3)).mapToObj(i -> randomValue(depth + 1)).toList());
            default -> v(Stream.of(FIELDS).filter(f -> R.nextInt(3) == 0).collect(Collectors.toMap(f -> f, f -> randomValue(depth + 1), (a, b) -> a, TreeMap::new)));
        };
    }
    static UiHost randomHost() {
        UiHost h = new UiHost();
        for (String c : CONTRACTS) if (R.nextBoolean()) h.offer(HostContract.of(c, 1 + R.nextInt(3)));
        for (String r : ROOTS) {
            if (R.nextInt(6) == 0) continue;
            HostContract c = HostContract.of(R.nextInt(3) == 0 ? pick(CONTRACTS) : natural(r), 1);
            if (R.nextInt(3) == 0) { DataType item = randomType(1); h.data().register(r, new DataCollection(DataType.list(item, "id")), c); continue; }
            DataType t = randomType(0);
            if (R.nextInt(4) == 0) h.data().registerEditable(r, new DataCell(t, DataState.MISSING), c, new EditPolicy("u:settings.apply", null));
            else h.data().register(r, new DataCell(t, DataState.MISSING), c);
        }
        for (String a : ACTIONS) if (R.nextInt(6) > 0) {
            HostContract c = HostContract.of(pick("t:session", "t:screen.pause", "u:hud", "fixture:actions"), 1);
            h.actions().register(ActionSpec.of(a, c, (DataType.Obj) DataType.object(Stream.of(FIELDS).filter(f -> R.nextInt(3) == 0).collect(Collectors.toMap(f -> f, f -> randomType(1), (x, y) -> x, TreeMap::new))), randomType(1)), (p, q) -> null);
        }
        return h;
    }
    static String natural(String root) {
        String c = (String) reflect(FixtureHost.class, "declaredContractOf", null, new Class<?>[]{String.class, Collection.class}, root, Arrays.asList(CONTRACTS));
        return c == null ? "t:session" : c;
    }

    record Need(int uiApi, String layoutSemantics, List<String> requires, List<UiManifest.HostRequirement> hostApis, List<UiManifest.HostRequirement> providers) implements UiRequirements { }
    static Need declaring(List<UiManifest.HostRequirement> apis) { return new Need(1, "flex-1", List.of(), apis, List.of()); }
    static List<List<Object>> pairs(List<UiManifest.HostRequirement> h) { return h.stream().map(x -> x.optional() ? List.<Object>of(x.id(), x.version(), true) : List.<Object>of(x.id(), x.version())).toList(); }

    // --- fixtures ---
    static String summary(FixtureHost f) {
        StringBuilder b = new StringBuilder();
        UiHost h = f.host();
        Map<String, String> commits = new HashMap<>();
        for (DataRoot r : h.data().roots()) {
            boolean col = r.source() instanceof DataCollection;
            UiValue value = col ? new UiValue.Arr(((DataCollection) r.source()).items()) : ((DataCell) r.source()).value();
            b.append(r.name()).append('|').append(r.contract().id()).append(" v").append(r.contract().version()).append('|').append(r.source().type().describe()).append('|')
                .append(json(value)).append('|').append(r.editable() ? r.edit().commitAction() : "").append(col ? "|list\n" : "|\n");
            if (r.editable()) commits.put(r.edit().commitAction(), r.name());
        }
        for (ActionSpec a : h.actions().specs()) {
            b.append(a.id()).append('|').append(a.contract().id()).append(" v").append(a.contract().version()).append('|').append(a.params().describe()).append('|').append(a.result().describe()).append('|')
                .append(a.reentrancy()).append('|').append(a.cancellable()).append('|').append(commits.containsKey(a.id()) ? "commits " + commits.get(a.id()) : answer(h, a.id())).append('\n');
        }
        return b.toString();
    }
    static String answer(UiHost h, String id) {
        try {
            Object entry = reflect(ActionRegistry.class, "entry", h.actions(), new Class<?>[]{String.class}, id);
            Method m = entry.getClass().getDeclaredMethod("handler"); m.setAccessible(true);
            Constructor<ActionContext> c = ActionContext.class.getDeclaredConstructor(CallSite.class, long.class); c.setAccessible(true);
            CompletableFuture<UiValue> r = ((ActionHandler) m.invoke(entry)).handle(UiValue.Obj.EMPTY, c.newInstance((CallSite) null, 1L)).toCompletableFuture();
            if (!r.isDone()) return "pending";
            return r.isCompletedExceptionally() ? "fails " + r.exceptionNow().getMessage() : "answers " + json(r.resultNow());
        } catch (Exception e) { throw new RuntimeException(e); }
    }
    static String problem(IllegalArgumentException e) { // Java's own words for an unknown enum constant are not kept
        return e.getMessage().startsWith("No enum constant") ? "enum" : e.getMessage().contains(" by >") ? "a collection needs an identity field" : e.getMessage();
    }
    static UiValue randomFixture() {
        Map<String, Object> f = new TreeMap<>(), data = new TreeMap<>(), cols = new TreeMap<>(), contracts = new TreeMap<>(), editable = new TreeMap<>(), actions = new TreeMap<>();
        boolean bad = R.nextInt(5) == 0;
        for (String r : ROOTS) {
            int k = R.nextInt(6);
            UiValue value = lastHost != null && lastHost.data().root(r) != null ? like(lastHost.data().root(r).source().type(), 0) : randomValue(0);
            if (k == 0) f.put(r, value);
            if (k == 1 || k == 2 || (bad && R.nextInt(9) == 0)) data.put(r, value);
            if (k == 3 || (bad && R.nextInt(9) == 0)) cols.put(r, collection(value));
            if (R.nextInt(5) == 0) contracts.put(r, R.nextInt(12) == 0 ? randomValue(3) : v(pick(CONTRACTS)));
            if (R.nextInt(7) == 0) editable.put(r, R.nextInt(6) == 0 ? randomValue(2) : v(Map.of("commit", pick("u:settings.apply", "u:" + r + ".apply", "t:apply"))));
        }
        for (String a : ACTIONS) if (R.nextInt(3) == 0) actions.put(a, action(a));
        if (bad) switch (R.nextInt(8)) {
            case 0 -> data.put(pick("no-id", "1st", "a.b", "", "caf\u00e9", "A[0]"), v(1));
            case 1 -> cols.put(pick("no-id", "x y"), v(Map.of()));
            case 2 -> contracts.put(pick(ROOTS), v(pick("plain", ":x", "", "a:")));
            case 3 -> actions.put(pick("plain", "a:", ":b", "a:b..c", "a:b.", "A:b", "a:b:c", "a.b:c", "", "a:.b"), v(Map.of()));
            case 4 -> actions.put(pick(ACTIONS), v(Map.of("reentrancy", pick("never", "", "PARALLEL ", "cancel"))));
            case 5 -> actions.put(pick(ACTIONS), v(Map.of("contract", pick("plain", ":x"))));
            case 6 -> editable.put(pick(ROOTS), v(Map.of("commit", pick("", "plain", "a:b."))));
            default -> f.put(pick("Odd root", "session.online", "x/y~z"), v(true));
        }
        if (!data.isEmpty()) f.put("data", R.nextInt(40) == 0 ? randomValue(3) : v(data));
        if (!cols.isEmpty()) f.put("collections", v(cols));
        if (!contracts.isEmpty()) f.put("contracts", v(contracts));
        if (!editable.isEmpty()) f.put("editable", v(editable));
        if (!actions.isEmpty()) f.put("actions", R.nextInt(40) == 0 ? randomValue(3) : v(actions));
        return sorted(R.nextInt(60) == 0 ? randomValue(2) : v(f));
    }
    static UiValue collection(UiValue value) {
        if (R.nextInt(25) == 0) return randomValue(2);
        Map<String, Object> m = new TreeMap<>();
        if (R.nextInt(4) == 0) m.put("identity", R.nextInt(6) == 0 ? v(3) : v(pick("id", "id", "name")));
        UiValue.Arr items = value instanceof UiValue.Arr a ? a : new UiValue.Arr(List.of());
        List<UiValue> out = new ArrayList<>();
        for (UiValue x : items.items()) if (x instanceof UiValue.Obj o && o.get("id") != null || R.nextInt(8) == 0) out.add(x);
        if (R.nextInt(8) > 0) m.put("items", R.nextInt(25) == 0 ? randomValue(2) : v(out));
        return v(m);
    }
    static UiValue action(String id) {
        if (R.nextInt(25) == 0) return randomValue(2);
        Map<String, Object> m = new TreeMap<>(), params = new TreeMap<>();
        ActionSpec there = lastHost == null ? null : lastHost.actions().spec(id);
        for (String p : FIELDS) {
            DataType t = there == null ? null : there.params().fields().get(p);
            if (t != null ? R.nextInt(9) > 0 : R.nextInt(12) == 0) params.put(p, R.nextInt(20) == 0 ? randomValue(3) : v(t instanceof DataType.Scalar s && R.nextInt(6) > 0 ? s.kind().wire() : pick("bool", "int", "number", "string", "color", "asset", "list", "object", "any", "odd")));
        }
        if (!params.isEmpty()) m.put("params", params);
        if (R.nextInt(3) == 0) m.put("result", there == null ? randomValue(1) : like(there.result(), 0));
        if (R.nextInt(6) == 0) m.put("pending", R.nextInt(5) == 0 ? v(1) : v(R.nextBoolean()));
        if (R.nextInt(6) == 0) m.put("error", R.nextInt(5) == 0 ? v(1) : v(pick("denied", "", "caf\u00e9")));
        if (R.nextInt(5) == 0) m.put("contract", R.nextInt(6) == 0 ? v(1) : v(there == null ? pick(CONTRACTS) : there.contract().id()));
        if (R.nextInt(6) == 0) m.put("reentrancy", R.nextInt(6) == 0 ? v(1) : v(pick("parallel", "cancel-previous", "CANCEL_PREVIOUS", "Reject-While_Pending")));
        return v(m);
    }
    static UiHost lastHost;

    static Object[] run(UiValue fixture, Need need, UiHost reference) {
        try {
            FixtureHost f = FixtureHost.of(fixture, need);
            List<String> c = reference == null ? null : f.compatibility(reference);
            return new Object[]{"out", hash(summary(f)), "compat", c == null ? null : c.isEmpty() ? "" : hash(String.join("\n", c)), "count", c == null ? null : c.size()};
        } catch (IllegalArgumentException e) {
            return new Object[]{"error", problem(e)};
        }
    }
    static void put(Object[] head, Object[] tail) { line(Stream.concat(Stream.of(head), Stream.of(tail)).toArray()); }

    // edits of a big fixture: [path, value] sets, [path] deletes
    static UiValue edit(UiValue u, List<String> path, int at, UiValue to) {
        String k = path.get(at);
        if (u instanceof UiValue.Arr a) {
            List<UiValue> items = new ArrayList<>(a.items()); int i = Integer.parseInt(k);
            if (at + 1 < path.size()) items.set(i, edit(items.get(i), path, at + 1, to)); else if (to == null) items.remove(i); else items.set(i, to);
            return new UiValue.Arr(items);
        }
        Map<String, UiValue> f = new TreeMap<>(((UiValue.Obj) u).fields());
        if (at + 1 < path.size()) f.put(k, edit(f.get(k), path, at + 1, to)); else if (to == null) f.remove(k); else f.put(k, to);
        return new UiValue.Obj(f);
    }
    static List<Object> randomEdit(UiValue u) {
        List<String> path = new ArrayList<>();
        List<String> names = new ArrayList<>(((UiValue.Obj) ((UiValue.Obj) u).get("data")).fields().keySet());
        while (true) {
            List<String> keys = u instanceof UiValue.Obj o ? List.copyOf(o.fields().keySet()) : u instanceof UiValue.Arr a ? IntStream.range(0, a.items().size()).mapToObj(String::valueOf).toList() : List.of();
            if (u instanceof UiValue.Obj && path.size() > 1 && R.nextInt(12) == 0) { path.add(pick("extra", "contract", "id")); break; }
            if (keys.isEmpty() || (path.size() > 1 && R.nextInt(5) == 0)) break;
            String k = pick(keys); path.add(k);
            u = u instanceof UiValue.Obj o ? o.get(k) : ((UiValue.Arr) u).items().get(Integer.parseInt(k));
        }
        return switch (R.nextInt(4)) { case 0 -> List.of(path); case 1 -> List.of(path, v(pick("string", "int", "bool", pick(names), "stonebreak:hud"))); default -> List.of(path, randomValue(2)); };
    }
    @SuppressWarnings("unchecked") static UiValue apply(UiValue base, List<List<Object>> edits) {
        for (List<Object> e : edits) base = edit(base, (List<String>) e.get(0), 0, e.size() == 1 ? null : (UiValue) e.get(1));
        return base;
    }
    static void game(String what, Path file, UiHost reference, int cases) throws Exception {
        byte[] bytes = Files.readAllBytes(file);
        UiValue base = CanonicalJson.parse(bytes, "x", new UiDiagnostics());
        Need need = declaring(reference.contracts().entrySet().stream().map(e -> new UiManifest.HostRequirement(e.getKey(), e.getValue())).toList());
        put(new Object[]{"op", "game", "file", what, "input", hash(bytes)}, run(base, need, reference));
        for (int i = 0; i < cases; i++) {
            List<List<Object>> edits = new ArrayList<>();
            UiValue u = base;
            for (int k = 1 + R.nextInt(3); k > 0; k--) { List<Object> e = randomEdit(u); edits.add(e); u = apply(u, List.of(e)); }
            put(new Object[]{"op", "game", "file", what, "input", hash(bytes), "edits", edits}, run(u, need, reference));
        }
    }

    // --- profiles, selectors ---
    static void profiles() {
        String[] ids = {"a:x", "a:y", "b:z"};
        for (int i = 0; i < 300; i++) {
            Need n = new Need(R.nextInt(3), pick("flex-1", "flex-1", "grid-9"), IntStream.range(0, R.nextInt(3)).mapToObj(k -> pick("ui-data", "ui-text", "ui-future", "x")).distinct().sorted().toList(), needs(ids), needs(ids));
            UiHostProfile p = new UiHostProfile(R.nextInt(3), Set.of(pick("flex-1", "flex-2"), "other"), offers(ids), offers(ids));
            line("op", "profile", "need", List.of(n.uiApi(), n.layoutSemantics(), n.requires(), pairs(n.hostApis()), pairs(n.providers())),
                "host", Map.of("uiApi", p.uiApi(), "layoutSemantics", List.copyOf(new TreeSet<>(p.layoutSemantics())), "hostApis", p.hostApis(), "providers", p.providers()),
                "out", hash(p.check(n).stream().map(d -> d + "\n").collect(Collectors.joining())));
        }
    }
    static List<UiManifest.HostRequirement> needs(String[] ids) { return Stream.of(ids).filter(x -> R.nextBoolean()).map(x -> new UiManifest.HostRequirement(x, 1 + R.nextInt(3), R.nextInt(3) == 0, Map.of())).toList(); }
    static Map<String, Integer> offers(String[] ids) { return Stream.of(ids).filter(x -> R.nextInt(3) > 0).collect(Collectors.toMap(x -> x, x -> 1 + R.nextInt(3))); }

    static void selectors() {
        String[] parts = {"#name", ".cls", "Button", "*", ":hover", ":mine", ":disabled", " ", " > ", ">", ", ", ",", "#a-b_1", ".x", "ListView", ":", "#", "  ", "button", "1", ".\u00e9"};
        for (int i = 0; i < 600; i++) {
            StringBuilder b = new StringBuilder();
            for (int k = 1 + R.nextInt(7); k > 0; k--) b.append(parts[R.nextInt(R.nextInt(3) == 0 ? parts.length : 14)]);
            String out;
            try {
                StringBuilder s = new StringBuilder();
                for (Selector x : SelectorParser.parseList(b.toString(), Set.of("mine"))) {
                    for (int k = 0; k < x.compounds().size(); k++) {
                        var c = x.compounds().get(k);
                        s.append(c.type() == null ? "*" : c.type()).append(c.names()).append(c.classes()).append(c.states()).append(k < x.combinators().size() && x.combinators().get(k) == Selector.Combinator.CHILD ? ">" : " ");
                    }
                    s.append(x.specificity()).append(';');
                }
                out = s.toString();
            } catch (IllegalArgumentException e) { out = e.getMessage(); }
            line("op", "selector", "in", b.toString(), "out", hash(out));
        }
    }

    // --- scripts ---
    static final class Shift { long x; Shift(long seed) { x = seed * 0x9E3779B97F4A7C15L + 1; } int next(int n) { x ^= x << 13; x ^= x >>> 7; x ^= x << 17; return (int) Long.remainderUnsigned(x, n); } }
    static final String[] TOKENS = {"ui.", "ui.qq(", "ui.setstate(", ":on('clik'", ":on(\"Pointer_Down\"", ":on( 'x\"", "function onOpen(", "function M.on_Input (", "function a:UPDATE(", "--", "--[[", "]]", "[==[", "]==]", "\"", "'", "\\", "\n", " ", "_", ".", ":", "x", "function ", "\t", "ui.TWEEN", "(", "\u001b"};
    static int boundary(byte[] b, int at) { while (at < b.length && (b[at] & 0xC0) == 0x80) at++; return Math.min(at, b.length); }
    static byte[] mutate(byte[] b, long seed) {
        Shift s = new Shift(seed);
        for (int k = 1 + s.next(4); k > 0; k--) {
            int from = boundary(b, s.next(b.length + 1)), to = boundary(b, from + s.next(12)), op = s.next(3);
            byte[] mid = op == 0 ? utf(TOKENS[s.next(TOKENS.length)]) : op == 1 ? new byte[0] : Arrays.copyOfRange(b, from, to);
            int rest = op == 1 ? to : from, at = op == 2 ? boundary(b, s.next(b.length + 1)) : from;
            if (op == 2) rest = at;
            byte[] out = new byte[at + mid.length + b.length - rest];
            System.arraycopy(b, 0, out, 0, at); System.arraycopy(mid, 0, out, at, mid.length); System.arraycopy(b, rest, out, at + mid.length, b.length - rest);
            b = out;
        }
        return b;
    }
    static int ties = 0;
    static String check(String source, String chunk) {
        StringBuilder b = new StringBuilder();
        for (UiScriptDiagnostic d : UiScriptChecker.check(source, chunk)) b.append(d.severity()).append(' ').append(d.code()).append(' ').append(d.chunk()).append(':').append(d.line()).append(' ').append(steady(d.message())).append('\n');
        return b.toString();
    }
    static String steady(String m) { // which of several equally near names it suggested changed from run to run: the catalog's first
        int at = m.indexOf("; did you mean ui.");
        if (!m.startsWith("ui.") || at < 0) return m;
        String name = m.substring(3, m.indexOf(' ')).toLowerCase(Locale.ROOT), said = m.substring(at + 18, m.length() - 1), first = null;
        int best = dist(name, said);
        for (var x : UiApiCatalog.of("ui")) { int d = dist(name, x.name()); if (d < best) throw new IllegalStateException(m); if (d == best && first == null) first = x.name(); }
        if (!first.equals(said)) ties++;
        return m.substring(0, at + 18) + first + "?";
    }
    static int dist(String a, String b) { return (int) reflect(UiScriptChecker.class, "distance", null, new Class<?>[]{String.class, String.class}, a, b.toLowerCase(Locale.ROOT)); }
    static String mutations(byte[] source, String chunk, int n) {
        StringBuilder b = new StringBuilder();
        for (int i = 1; i <= n; i++) b.append(hash(check(new String(mutate(source, i), StandardCharsets.UTF_8), chunk)), 0, 8);
        return b.toString();
    }

    // --- references ---
    static String references(OmuiArchive a) { return UiReferences.identityReferences(a).stream().map(r -> r.kind() + "|" + r.where() + "|" + r.targetKey() + "\n").collect(Collectors.joining()); }
    static String rename(OmuiArchive a, String node, String name) {
        UiReferences.RenameImpact i;
        try { i = UiReferences.renameImpact(a, node, name); } catch (NullPointerException e) { return "|\n"; } // a node without a name
        StringBuilder b = new StringBuilder((i.oldName() == null ? "" : i.oldName()) + "|" + String.join(",", i.ruleChanges()) + "|" + String.join(",", i.scriptMentions()));
        if (i.oldName() == null) return "|\n";
        i.rewrittenSheets().forEach((id, s) -> { b.append('|').append(id); s.rules().forEach(r -> b.append('{').append(r.selector()).append('}')); });
        return b.append('\n').toString();
    }
    static OmuiArchive patched(OmuiArchive a, List<String> selectors, String script) {
        return a.withStyle(new UiStyleSheet("patch", Map.of(), List.of(), selectors.stream().map(s -> new UiStyleSheet.StyleRule(s, Map.of(), List.of(), Map.of())).toList(), Map.of())).withScript("patch", script);
    }
    static void document(String where, String file, byte[] bytes, int patches, int mutants) throws Exception {
        OmuiArchive a;
        try { a = OmuiReader.read(bytes).archive(); } catch (UiFormatException e) { System.err.println("unreadable " + file); return; }
        List<UiNode> nodes = a.document().root().flatten();
        StringBuilder all = new StringBuilder();
        for (UiNode n : nodes) all.append(rename(a, n.id(), "renamed"));
        List<Object> scripts = new ArrayList<>(), cases = new ArrayList<>();
        for (var s : a.scripts().entrySet()) scripts.add(List.of(s.getKey(), hash(check(s.getValue(), s.getKey() + ".lua")), mutations(utf(s.getValue()), s.getKey() + ".lua", mutants)));
        List<UiNode> named = nodes.stream().filter(n -> n.name() != null).toList();
        for (int i = 0; i < patches && !named.isEmpty(); i++) {
            UiNode n = pick(named); String h = "#" + n.name(); List<String> selectors = new ArrayList<>(); StringBuilder script = new StringBuilder();
            for (int k = R.nextInt(5); k > 0; k--) { StringBuilder s = new StringBuilder(); for (int j = 1 + R.nextInt(4); j > 0; j--) s.append(pick(h, h, h + "x", h + "-x", h + "_", ".c", "Button", ":hover", " ", " > ", ", ", "#other")); selectors.add(s.toString()); }
            for (int k = R.nextInt(5); k > 0; k--) { for (int j = 1 + R.nextInt(5); j > 0; j--) script.append(pick("\"", "'", h, h, h + "x", h + "-", " ui.q(", "a", "caf\u00e9")); script.append('\n'); }
            String to = pick("fresh", n.name() + "2", n.name(), "x");
            cases.add(List.of(n.id(), to, selectors, script.toString(), hash(rename(patched(a, selectors, script.toString()), n.id(), to))));
        }
        line("op", "document", "where", where, "file", file, "input", hash(bytes), "references", hash(references(a)), "renames", hash(all.toString()), "scripts", scripts, "patches", cases);
    }
    static List<Path> files(Path root, String suffix) throws Exception { try (var s = Files.walk(root)) { return s.filter(p -> p.toString().endsWith(suffix) && Files.isRegularFile(p)).sorted(Comparator.comparing(Path::toString)).toList(); } }

    public static void main(String[] args) throws Exception {
        if (args.length == 2) { System.out.print(check(new String(mutate(Files.readAllBytes(Path.of(args[0])), Long.parseLong(args[1])), StandardCharsets.UTF_8), "x.lua")); return; }
        com.stonebreak.ui.runtime.GameUiHost.declaration();
        line("op", "aliases", "in", new TreeMap<>(UiVocabulary.widgetAliases()));
        line("op", "api", "version", UiApiCatalog.VERSION, "count", UiApiCatalog.MEMBERS.size(), "out", hash(UiApiCatalog.MEMBERS.stream().map(m -> m.owner() + "|" + m.name() + "|" + m.params() + "|" + m.returns() + "|" + m.doc() + "|" + m.field() + "\n").collect(Collectors.joining())));
        for (int h = 0; h < 12; h++) {
            UiValue d = describe(randomHost());
            lastHost = host(d);
            line("op", "host", "in", d);
            for (int i = 0; i < 100; i++) {
                List<UiManifest.HostRequirement> apis = new ArrayList<>();
                for (String c : CONTRACTS) if (R.nextInt(3) > 0) apis.add(new UiManifest.HostRequirement(c, 1 + R.nextInt(3)));
                if (R.nextInt(80) == 0) apis.add(new UiManifest.HostRequirement(pick("plain", "u:zero"), 0));
                UiValue f = randomFixture();
                put(new Object[]{"op", "fixture", "need", pairs(apis), "in", f}, run(f, declaring(apis), lastHost));
            }
        }
        UiValue game = describe(com.stonebreak.ui.runtime.GameUiHost.declaration().host());
        line("op", "host", "in", game);
        game("repo", OM.resolve("test-fixtures/stonebreak/resources/ui/fixtures/game-host.fixture.json"), host(game), 400);
        game("game", GAME.resolve("fixtures/game-host.fixture.json"), host(game), 100);
        profiles();
        selectors();
        Path tests = OM.resolve("openmason-engine/engine-ui/src/test/resources/ui");
        for (Path p : files(tests, ".lua")) line("op", "script", "file", tests.relativize(p).toString(), "out", hash(check(Files.readString(p), "x.lua")), "mutants", mutations(Files.readAllBytes(p), "x.lua", 400));
        for (String chunk : List.of("t:ui/common", "a very long chunk name that Lua has to cut because it does not fit into its buffer.lua", " x", "")) for (String s : List.of("local = 1", "x = 'open", "return", "\u001bLua ui.nope"))
            line("op", "chunk", "in", s, "chunk", chunk, "out", hash(check(s, chunk)));
        for (String s : List.of("x:on(\"a:on(\")y(\"click\")", "x = \"a\\\" ui.nope\" ui.nope2()", "x = 'a\\\\' ui.nope()", "x = 'a\\\n ui.nope' ui.nip()", "--[==[ ui.nope ]] ]==] ui.nipe()", "--[=x ui.nope\n ui.nopf()", "-- ui.a\nui.b()", "[[ ui.a ]] ui.b()", "a[b[1]] = ui.c()",
                "a.ui.nope() b:ui.nope() _ui.nope() ui.ui.nope() 3ui.nope()", "ui . nope() ui.\n nope() ui.9x()", "caf\u00e9ui.nope()", "function  on_Open () end", "function M.x.onOpen() end", "function M:onclose() end function M.on_close() end", "myfunction onOpen()", "function(onOpen) end",
                "function onOpen", "function function onOpen()", "function onOpen.on_open()", "x:on('POINTER-down') x:on('pointer_down') x:on('pointer down')", "x:on('') x:on(''') x:on('a\nb')", "x:on(\u00a0'clik')", "x:on('click", "function ONUPDATE() end function up_date() end function UPDATE() end",
                "ui.Q() ui.qall() ui.qAl() ui.setStat() ui.zzzzzz() ui._q() ui.q_()", "\"unfinished ui.nope", "--[[ unfinished ui.nope", "[==[ unfinished ui.nope ]=]", "ui.", "", "\u001b", "-", "--", "[", "[="))
            line("op", "chunk", "in", s, "chunk", "m.lua", "out", hash(check(s, "m.lua")));
        for (Path p : files(tests, ".omui")) document("tests", tests.relativize(p).toString(), Files.readAllBytes(p), 60, 200);
        Path shared = OM.resolve("test-fixtures/stonebreak/resources/ui");
        for (Path p : files(shared, ".omui")) document("fixtures", shared.relativize(p).toString(), Files.readAllBytes(p), 20, 100);
        for (Path p : files(GAME.resolve("content"), ".omui")) document("game", GAME.relativize(p).toString(), Files.readAllBytes(p), 5, 40);
        Files.writeString(Path.of("java_checks.jsonl"), OUT); try (var z = new java.util.zip.ZipOutputStream(Files.newOutputStream(Path.of("java_checks.zip")))) { z.setLevel(9); z.putNextEntry(new java.util.zip.ZipEntry("java_checks.jsonl")); z.write(utf(OUT.toString())); z.closeEntry(); }
        System.err.println(OUT.length() + " bytes, suggestions that were a tie: " + ties);
    }
}
