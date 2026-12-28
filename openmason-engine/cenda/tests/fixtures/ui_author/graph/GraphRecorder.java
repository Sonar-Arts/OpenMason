package com.openmason.engine.ui.graph;

import com.openmason.engine.format.omui.*;
import com.openmason.engine.format.omui.UiGraph.*;
import com.openmason.engine.format.omui.io.*;
import com.openmason.engine.ui.graph.edit.*;
import com.openmason.engine.ui.runtime.UiDocumentSource;
import com.openmason.engine.ui.runtime.UiDocs;
import java.io.*;
import java.nio.*;
import java.nio.charset.StandardCharsets;
import java.nio.file.*;
import java.util.*;
import java.util.stream.*;

/** Records what the last Java version of the behaviour graphs answered; ui_author_graph_test.cpp replays it. */
public final class GraphRecorder {

    // ── the CL value encoding ──
    static void u32(ByteArrayOutputStream o, int v) { o.writeBytes(ByteBuffer.allocate(4).order(ByteOrder.LITTLE_ENDIAN).putInt(v).array()); }
    static void bytes(ByteArrayOutputStream o, byte[] b) { o.write(5); u32(o, b.length); o.writeBytes(b); }
    static void enc(ByteArrayOutputStream o, Object v) {
        switch (v) {
            case null -> o.write(0);
            case UiValue.Null n -> o.write(0);
            case UiValue.Bool b -> o.write(b.value() ? 2 : 1);
            case Boolean b -> o.write(b ? 2 : 1);
            case UiValue.Num n -> enc(o, n.value());
            case Number n when n.doubleValue() == Math.rint(n.doubleValue()) && Math.abs(n.doubleValue()) <= 9007199254740992.0 -> { o.write(4); o.writeBytes(ByteBuffer.allocate(8).order(ByteOrder.LITTLE_ENDIAN).putLong(n.longValue()).array()); }
            case Number n -> { o.write(3); o.writeBytes(ByteBuffer.allocate(8).order(ByteOrder.LITTLE_ENDIAN).putDouble(n.doubleValue()).array()); }
            case UiValue.Str s -> enc(o, s.value());
            case String s -> bytes(o, s.getBytes(StandardCharsets.UTF_8));
            case byte[] b -> bytes(o, b);
            case UiValue.Arr a -> enc(o, a.items());
            case Collection<?> c -> { o.write(6); u32(o, c.size()); c.forEach(i -> enc(o, i)); }
            case UiValue.Obj m -> enc(o, m.fields());
            case Map<?, ?> m -> { o.write(7); u32(o, m.size()); m.forEach((k, x) -> { enc(o, k); enc(o, x); }); }
            default -> throw new IllegalArgumentException(v.getClass().toString());
        }
    }
    static Map<String, Object> map(Object... kv) {
        Map<String, Object> m = new LinkedHashMap<>();
        for (int i = 0; i < kv.length; i += 2) if (kv[i + 1] != null) m.put((String) kv[i], kv[i + 1]);
        return m;
    }
    static List<Object> list(Object... v) { return new ArrayList<>(Arrays.asList(v)); }

    /** All of an answer for the first graphs, its SHA-256 as encoded for the others. */
    static Object brief(Object v) {
        if (GRAPHS.size() < 40) return v;
        ByteArrayOutputStream o = new ByteArrayOutputStream();
        enc(o, v);
        return UiBytes.sha256(o.toByteArray());
    }

    // ── answers ──
    static Object port(PortSpec p) {
        Map<String, Object> m = map("name", p.name(), "type", p.type().wire(), "optional", p.optional(), "doc", p.doc());
        if (p.defaultValue() != null) m.put("defaultValue", p.defaultValue());
        return m;
    }
    static Object ports(List<PortSpec> l) { return l.stream().map(GraphRecorder::port).toList(); }
    static Object ports(NodePorts p) { return map("inputs", ports(p.inputs()), "outputs", ports(p.outputs())); }
    static Object fn(LuaFunction f) {
        return map("module", f.module(), "name", f.name(), "global", f.global(), "params", ports(f.params()), "returns", ports(f.returns()), "async", f.async(), "doc", f.doc(), "line", f.line());
    }
    static Object kind(NodeKind k) {
        List<Object> props = new ArrayList<>();
        for (PropSpec p : k.props()) {
            Map<String, Object> m = map("name", p.name(), "kind", p.kind().name(), "required", p.required(), "options", p.options(), "doc", p.doc());
            if (p.defaultValue() != null) m.put("defaultValue", p.defaultValue());
            props.add(m);
        }
        return map("id", k.id(), "version", k.version(), "title", k.title(), "category", k.category(), "doc", k.doc(), "props", props, "isEvent", k.isEvent());
    }
    /** The one message that was a Java NullPointerException's. */
    static String mended(String message) { return message.replaceAll("cannot resolve ports: .*", "cannot resolve ports: the template is malformed"); }
    static Object diags(List<GraphDiagnostic> l) {
        return l.stream().map(d -> list(d.severity().name(), d.code().name(), d.graph(), d.function(), d.node(), d.port(), mended(d.message()))).toList();
    }
    static String sha(UiGraph g) { return GraphCompiler.sourceSha256(g); }

    // ── scenes ──
    record Scene(String name, OmuiArchive doc, Map<String, OmuiArchive> components, Map<String, String> scripts) {
        UiDocumentSource source() { return UiDocumentSource.of(components, Map.of(), scripts); }
        GraphEnvironment env() { return DocumentEnvironment.of(doc, source()); }
    }
    static final List<Scene> SCENES = new ArrayList<>();
    static int scene(String name, OmuiArchive doc, Map<String, OmuiArchive> c, Map<String, String> s) { SCENES.add(new Scene(name, doc, c, s)); return SCENES.size() - 1; }

    static Object omui(OmuiArchive a) {
        Map<String, Object> graphs = new LinkedHashMap<>(), clips = new LinkedHashMap<>(), machines = new LinkedHashMap<>();
        a.graphs().forEach((k, v) -> graphs.put(k, GraphCodec.write(v)));
        a.animations().forEach((k, v) -> clips.put(k, AnimationCodec.write(v)));
        a.stateMachines().forEach((k, v) -> machines.put(k, StateMachineCodec.write(v)));
        return map("manifest", ManifestCodec.write(a.manifest()), "document", DocumentCodec.write(a.document()), "graphs", graphs, "animations", clips, "stateMachines", machines,
            "scripts", a.scripts(), "dependencies", DependencyCodec.write(a.dependencies()));
    }
    static Object record(Scene s) {
        Map<String, Object> comps = new LinkedHashMap<>();
        s.components.forEach((k, v) -> comps.put(k, omui(v)));
        GraphEnvironment env = s.env();
        Map<String, Object> m = map("name", s.name, "document", omui(s.doc), "components", comps, "scripts", s.scripts,
            "elements", env.elements().stream().map(e -> map("path", e.path(), "type", e.type())).toList(), "functions", env.luaFunctions().stream().map(GraphRecorder::fn).toList(),
            "modules", new ArrayList<>(env.modules()));
        try {
            m.put("derived", GraphDerived.compileAll(s.doc, s.source()).stream().map(d -> map("name", d.name(), "kind", d.kind().wire(), "source", d.source(), "bytes", d.bytes().toArray(),
                "compiler", d.compiler(), "compilerVersion", d.compilerVersion())).toList());
        } catch (UiFormatException e) {
            m.put("refused", e.diagnostics().stream().map(d -> list(d.severity().name(), d.code().name(), d.entry(), d.pointer(), mended(d.message()))).toList());
        }
        return m;
    }

    // ── graphs ──
    static final List<Object> GRAPHS = new ArrayList<>();
    static final Set<String> SEEN = new HashSet<>();
    static int compiled, broken, codes[] = new int[GraphDiagnostic.Code.values().length], lua, tableUnits;
    static void graph(int scene, UiGraph g) {
        if (!SEEN.add(scene + sha(g))) return;
        if (System.getenv("SHOW") != null && GRAPHS.size() < 60) System.out.println(GraphCompiler.validate(g, SCENES.get(scene).env()).stream().filter(GraphDiagnostic::isError).limit(2).toList());
        GraphEnvironment env = SCENES.get(scene).env();
        List<GraphDiagnostic> d = GraphCompiler.validate(g, env);
        d.forEach(x -> codes[x.code().ordinal()]++);
        CompiledGraph c = GraphCompiler.compile(g, env, false);
        CompiledGraph dbg = GraphCompiler.compile(g, env, true);
        Map<String, Object> m = map("scene", scene, "graph", GraphCodec.write(g), "diagnostics", diags(d), "sorted", brief(diags(c.diagnostics())), "sha", c.sourceSha256(), "inputs", GraphInputs.sha256(g, env));
        if (c.ok()) {
            compiled++;
            lua += c.lua().length();
            m.put("lua", GRAPHS.size() < 150 ? c.lua() : brief(c.lua()));
            m.put("debug", brief(dbg.lua()));
            m.put("script", brief(GraphScripts.convert(c)));
            List<Object> lines = new ArrayList<>();
            int n = c.lua().split("\n", -1).length;
            String last = null;
            for (int i = 1; i <= n; i++) {  // [line, function, node, kind] where the owner changes
                SourceMap.Location l = c.sourceMap().at(i);
                String key = l == null ? "" : l.key() + " " + l.kind();
                if (!key.equals(last)) lines.add(l == null ? list(i, "", "", "") : list(i, l.function(), l.node(), l.kind()));
                last = key;
            }
            m.put("map", brief(lines));
        } else broken++;
        Map<String, Object> bodies = new LinkedHashMap<>();
        bodies.put("", bodyPorts(env, g, null));
        for (GraphFunction f : g.functions()) bodies.put(f.id(), bodyPorts(env, g, f));
        m.put("ports", brief(bodies));
        GRAPHS.add(m);
    }
    static Object bodyPorts(GraphEnvironment env, UiGraph g, GraphFunction f) {
        List<Object> out = new ArrayList<>();
        for (GraphNode n : f == null ? g.nodes() : f.nodes()) out.add(list(n.id(), ports(portsOf(env, g, f, n))));
        return out;
    }
    static NodePorts portsOf(GraphEnvironment env, UiGraph g, GraphFunction f, GraphNode n) {
        NodeKind k = NodeKinds.get(n.kind());
        try { return k == null ? NodePorts.NONE : k.ports(new KindContext(env, g, f), n); } catch (RuntimeException e) { return NodePorts.NONE; }
    }

    // ── random graphs ──
    static final class Gen {
        final Random r;
        final GraphEnvironment env;
        final double sloppy;  // how often something is wrong
        UiGraph skeleton;
        GraphFunction fn;
        List<GraphNode> nodes = new ArrayList<>();
        List<GraphEdge> edges = new ArrayList<>();
        Map<String, NodePorts> ports = new HashMap<>();
        int n;
        static final List<NodeKind> PURE = NodeKinds.all().stream().filter(k -> k.pure() != null && k.statement() == null).toList();
        static final List<NodeKind> STATEMENTS = NodeKinds.all().stream().filter(k -> k.statement() != null).toList();
        static final List<NodeKind> EVENTS = NodeKinds.all().stream().filter(NodeKind::isEvent).toList();
        static final String[] NAMES = {"score", "b", "value", "end", "x_1", "Name", "text", "exec2", "_t"};

        Gen(long seed, GraphEnvironment env, double sloppy) { r = new Random(seed); this.env = env; this.sloppy = sloppy; }
        boolean p(double x) { return r.nextDouble() < x; }
        <T> T pick(List<T> l) { return l.isEmpty() ? null : l.get(r.nextInt(l.size())); }
        <T> T pick(T[] l) { return l[r.nextInt(l.length)]; }

        UiValue literal(PortType t) {
            if (p(sloppy)) t = PortType.values()[1 + r.nextInt(9)];
            return switch (t) {
                case BOOL -> UiValue.of(r.nextBoolean());
                case INT -> UiValue.of(r.nextInt(200) - 60);
                case NUMBER -> UiValue.of(p(0.5) ? r.nextInt(9) : Math.round(r.nextGaussian() * 1e6) / Math.pow(10, r.nextInt(12)));
                case STRING, ASSET -> UiValue.of(pick(new String[]{"", "hi", "a\"b\\", "naïve \u4e16 \uD83D\uDE00", "x\ny\t", "50%", "{n}"}));
                case COLOR -> UiValue.of("#FF8800");
                case LIST -> new UiValue.Arr(IntStream.range(0, r.nextInt(4)).mapToObj(i -> literal(PortType.values()[2 + r.nextInt(4)])).toList());
                case OBJECT -> new UiValue.Obj(Map.of(pick(NAMES), literal(PortType.INT), "na-me", literal(PortType.STRING)));
                default -> p(0.1) ? UiValue.NULL : literal(PortType.values()[2 + r.nextInt(8)]);
            };
        }

        List<PortSpec> randomPorts(int max, double exec) {
            List<PortSpec> out = new ArrayList<>();
            int count = r.nextInt(max + 1);
            Set<String> used = new HashSet<>();
            for (int i = 0; i < count; i++) {
                String name = pick(NAMES) + (p(0.5) ? i : "");
                if (used.add(name) || p(sloppy)) out.add(new PortSpec(name, p(exec) ? PortType.EXEC : PortType.values()[2 + r.nextInt(8)], null, false, ""));
            }
            return out;
        }

        UiValue prop(PropSpec s, Map<String, UiValue> so) {
            if (p(sloppy)) return pick(List.of(UiValue.of("nope"), UiValue.of(1.5), UiValue.TRUE, UiValue.of(""), UiValue.of("#bad id"), UiValue.NULL, new UiValue.Arr(List.of(UiValue.of("a")))));
            String text = switch (s.kind()) {
                case ELEMENT -> pick(env.elements()).path();
                case VARIABLE -> skeleton.variables().isEmpty() ? null : pick(s.doc().startsWith("an int") && sloppy == 0 ? skeleton.variables().stream().filter(v -> v.type() == ValueType.INT || v.type() == ValueType.NUMBER).toList() : skeleton.variables()).name();
                case FUNCTION -> skeleton.functions().isEmpty() ? null : pick(skeleton.functions()).id();
                case CLIP -> pick(List.copyOf(env.clips()));
                case STATE_MACHINE -> pick(List.copyOf(env.stateMachines()));
                case MACHINE_STATE -> env.document().stateMachines().isEmpty() ? null : pick(env.document().stateMachines().values().iterator().next().states()).name();
                case MODULE -> null;
                case LUA_FUNCTION -> {
                    LuaFunction f = pick(env.luaFunctions());
                    if (f != null) so.put("module", UiValue.of(f.module()));
                    yield f == null ? null : f.name();
                }
                case ENUM -> pick(s.options());
                case IDENT -> pick(NAMES);
                case DATA_PATH -> pick(new String[]{"session.online", "a.b[3].c", "list[0]", sloppy > 0 ? ".rel" : "x"});
                case ACTION -> pick(new String[]{"game:screen.pause", "t:net/ping", sloppy > 0 ? "bad" : "a:b"});
                case STYLE_PROPERTY -> pick(new String[]{"opacity", "translate-y", "--accent", "color"});
                case WIDGET_PROPERTY -> "text";
                case EVENT_NAME -> pick(new String[]{"click", "pointer-enter", "drag-over", "text-input"});
                case TEMPLATE -> pick(new String[]{"n={n}", "{{x}} {a}/{b}{a}", "plain \"q\"", "{end}", sloppy > 0 ? pick(new String[]{"{", "a}b", "{a-b}"}) : "{a}{{"});
                case TEXT -> fn == null ? null : pick(CallKinds.execOutputs(fn).stream().map(PortSpec::name).toList());
                case SIGNAL -> {
                    var all = new ArrayList<>(env.elements().stream().filter(e -> e.contract() != null && !e.contract().events().isEmpty()).toList());
                    var own = env.ownContract();
                    if (!so.containsKey("target")) yield own == null || own.events().isEmpty() ? null : pick(own.events()).name();
                    var e = pick(all);
                    if (e != null) so.put("target", UiValue.of(e.path()));
                    yield e == null ? null : pick(e.contract().events()).name();
                }
                default -> null;
            };
            if (text != null) return UiValue.of(text);
            return switch (s.kind()) {
                case BOOL -> UiValue.of(r.nextBoolean());
                case INT -> UiValue.of(2 + r.nextInt(4));
                case PARAMS -> new UiValue.Arr(randomPorts(3, 0).stream().map(q -> (UiValue) new UiValue.Obj(Map.of("name", UiValue.of(q.name()), "type", UiValue.of(q.type().wire())))).toList());
                case NAMES -> new UiValue.Arr(randomPorts(3, 0).stream().map(q -> (UiValue) UiValue.of(q.name())).toList());
                default -> null;
            };
        }

        /** Another kind when this one cannot be right here. */
        NodeKind usable(NodeKind k, List<NodeKind> from) {
            while (sloppy == 0) {
                boolean numeric = skeleton.variables().stream().anyMatch(v -> v.type() == ValueType.INT || v.type() == ValueType.NUMBER);
                boolean signals = env.elements().stream().anyMatch(e -> e.contract() != null && !e.contract().events().isEmpty());
                boolean bad = k.id().equals("ui:signal.emit") && env.ownContract() == null || k.id().equals("ui:event.signal") && !signals || k.id().startsWith("ui:variable") && skeleton.variables().isEmpty()
                    || k.id().equals("ui:variable.increment") && !numeric || k.id().equals("ui:function.call") && skeleton.functions().isEmpty() || k.id().equals("lua:call") && env.luaFunctions().isEmpty()
                    || k.id().matches("ui:anim.(play|stop|set-speed|seek)") && env.clips().isEmpty() || k.id().matches("ui:anim.(set|machine)-state") && env.stateMachines().isEmpty()
                    || sync && k.id().matches("ui:(flow.wait|action.invoke|anim.tween|anim.play|anim.set-state|function.call)") || sync && k.id().equals("lua:call");
                if (!bad) return k;
                k = pick(from);
            }
            return k;
        }
        boolean sync;

        String add(NodeKind k) {
            Map<String, UiValue> props = new LinkedHashMap<>();
            for (PropSpec s : k.props()) if (s.required() || p(0.6)) {
                UiValue v = prop(s, props);
                if (v != null) props.put(s.name(), v);
            }
            if (!k.id().equals("lua:call")) props.remove("module");
            String tail = k.id().substring(k.id().lastIndexOf('.') + 1).replace(':', '_');
            String id = switch (r.nextInt(12)) { case 0 -> tail + "-" + n; case 1 -> n + tail; case 2 -> "a_rather_long_node_name_that_goes_on_and_on_" + n; default -> tail + n; };
            n++;
            GraphNode node = new GraphNode(id, k.id(), 1, r.nextInt(1000), r.nextInt(600), Map.of(), props, Map.of());
            nodes.add(node);
            ports.put(id, portsOf(env, skeleton, fn, node));
            return id;
        }

        record Out(String node, PortSpec port) { }

        /** Gives every data input something: a link from what ran before, a pure node, a literal or nothing. */
        void feed(String id, List<Out> scope, int depth) {
            Map<String, UiValue> literals = new LinkedHashMap<>();
            for (PortSpec in : ports.get(id).dataInputs()) {
                double x = r.nextDouble();
                if (x < 0.45) {
                    List<Out> fits = scope.stream().filter(o -> in.type().accepts(o.port.type()) != PortType.Assign.NONE).toList();
                    Out o = pick(p(sloppy) ? scope : fits);
                    if (o != null) { edges.add(new GraphEdge(o.node, o.port.name(), id, in.name(), Map.of())); continue; }
                }
                if (x < 0.75 && depth < 3) {
                    String src = add(usable(pick(PURE), PURE));
                    feed(src, scope, depth + 1);
                    PortSpec out = pick(ports.get(src).dataOutputs().stream().filter(o -> in.type().accepts(o.type()) != PortType.Assign.NONE).toList());
                    if (out != null) {
                        edges.add(new GraphEdge(src, out.name(), id, in.name(), Map.of()));
                        if (p(0.5)) scope.add(new Out(src, out));
                        continue;
                    }
                    nodes.removeIf(q -> q.id().equals(src));
                    edges.removeIf(e -> e.toNode().equals(src));
                    ports.remove(src);
                }
                if (in.defaultValue() == null && !in.optional() || p(0.5)) literals.put(in.name(), literal(in.type()));
            }
            if (literals.isEmpty()) return;
            for (int i = 0; i < nodes.size(); i++) if (nodes.get(i).id().equals(id)) {
                GraphNode o = nodes.get(i);
                nodes.set(i, new GraphNode(id, o.kind(), 1, o.x(), o.y(), literals, o.props(), Map.of()));
            }
        }

        void grow(String id, List<Out> before, List<String> unit, int budget) {
            unit.add(id);
            List<Out> scope = new ArrayList<>(before);
            for (PortSpec o : ports.get(id).dataOutputs()) scope.add(new Out(id, o));
            for (PortSpec ex : ports.get(id).execOutputs()) {
                if (budget <= 0 || p(0.12)) {
                    if (fn != null && p(0.9)) {
                        String ret = add(NodeKinds.get("ui:function.return"));
                        feed(ret, scope, 1);
                        edges.add(new GraphEdge(id, ex.name(), ret, "exec", Map.of()));
                    }
                    continue;
                }
                if (unit.size() > 2 && p(0.18)) {  // a join, or a loop
                    String to = pick(unit.subList(1, unit.size()));
                    if (sloppy == 0 && !sync) {
                        String wait = add(NodeKinds.get("ui:flow.wait"));
                        edges.add(new GraphEdge(id, ex.name(), wait, "exec", Map.of()));
                        edges.add(new GraphEdge(wait, "then", to, "exec", Map.of()));
                        continue;
                    }
                    edges.add(new GraphEdge(id, ex.name(), to, "exec", Map.of()));
                    continue;
                }
                NodeKind k = p(0.3) ? NodeKinds.get(pick(new String[]{"ui:flow.branch", "ui:flow.sequence", "ui:flow.for-each", "ui:flow.wait", "ui:function.call"})) : pick(STATEMENTS);
                String next = add(usable(k, STATEMENTS));
                if (!ports.get(next).hasExecInput()) { feed(next, scope, 0); continue; }
                feed(next, scope, 0);
                edges.add(new GraphEdge(id, ex.name(), next, "exec", Map.of()));
                grow(next, scope, unit, budget - 1);
            }
        }

        UiGraph build(int units, int budget) {
            List<GraphVariable> vars = new ArrayList<>();
            for (int i = r.nextInt(5); i > 0; i--) {
                ValueType t = ValueType.values()[r.nextInt(8)];
                vars.add(new GraphVariable(pick(NAMES) + i, t, p(0.3) ? null : literal(PortType.of(t)), Map.of()));
            }
            List<GraphFunction> sigs = new ArrayList<>();
            for (int i = r.nextInt(4); i > 0; i--) {
                boolean exec = p(0.5);
                List<GraphPort> in = new ArrayList<>(randomPorts(3, 0).stream().map(q -> new GraphPort(q.name(), q.type().wire(), Map.of())).toList());
                List<GraphPort> out = new ArrayList<>(randomPorts(3, 0).stream().map(q -> new GraphPort(q.name(), q.type().wire(), Map.of())).toList());
                if (exec) { in.addFirst(new GraphPort("exec", "exec", Map.of())); for (int e = r.nextInt(4); e > 0; e--) out.add(new GraphPort("exit" + e, "exec", Map.of())); }
                sigs.add(new GraphFunction(pick(new String[]{"calc", "do-it", "end", "f"}) + i, in, out, List.of(), List.of(), Map.of()));
            }
            skeleton = new UiGraph("g/random_" + r.nextInt(99), vars, List.of(), List.of(), sigs, Map.of());
            List<GraphFunction> fns = new ArrayList<>();
            for (GraphFunction s : skeleton.functions()) {
                begin(s);
                String entry = add(NodeKinds.get("ui:function.entry"));
                if (CallKinds.isExec(s)) grow(entry, new ArrayList<>(), new ArrayList<>(), budget);
                else {
                    List<Out> scope = new ArrayList<>();
                    for (PortSpec o : ports.get(entry).dataOutputs()) scope.add(new Out(entry, o));
                    String ret = add(NodeKinds.get("ui:function.return"));
                    feed(ret, scope, 0);
                }
                fns.add(new GraphFunction(s.id(), s.inputs(), s.outputs(), nodes, edges, Map.of()));
            }
            begin(null);
            for (int i = 0; i < units; i++) {
                NodeKind event = usable(pick(EVENTS), EVENTS);
                sync = event.id().equals("ui:event.close") || event.id().equals("ui:event.update");
                grow(add(event), new ArrayList<>(), new ArrayList<>(), budget);
                sync = false;
            }
            return new UiGraph(skeleton.id(), vars, nodes, edges, fns, Map.of());
        }
        void begin(GraphFunction f) { fn = f; nodes = new ArrayList<>(); edges = new ArrayList<>(); ports = new HashMap<>(); }

        /** Breaks a body somewhere. */
        UiGraph mutate(UiGraph g) {
            for (int i = 1 + r.nextInt(3); i > 0; i--) {
                boolean inFn = !g.functions().isEmpty() && p(0.4);
                GraphFunction f = inFn ? pick(g.functions()) : null;
                List<GraphNode> ns = new ArrayList<>(inFn ? f.nodes() : g.nodes());
                List<GraphEdge> es = new ArrayList<>(inFn ? f.edges() : g.edges());
                if (ns.isEmpty()) continue;
                int at = r.nextInt(ns.size());
                GraphNode x = ns.get(at);
                GraphEdge e = pick(es);
                switch (r.nextInt(13)) {
                    case 0 -> ns.remove(at);
                    case 1 -> ns.set(at, new GraphNode(x.id(), pick(NodeKinds.all()).id(), 1, x.x(), x.y(), x.inputs(), x.props(), Map.of()));
                    case 2 -> ns.set(at, new GraphNode(x.id(), pick(new String[]{"ui:nope", "game:thing", x.kind()}), 2, x.x(), x.y(), x.inputs(), x.props(), Map.of()));
                    case 3 -> { Map<String, UiValue> pr = new HashMap<>(x.props()); if (!pr.isEmpty()) pr.put(pick(List.copyOf(new TreeSet<>(pr.keySet()))), pick(List.of(UiValue.of("nope"), UiValue.of(3), UiValue.NULL, UiValue.FALSE, UiValue.of("")))); ns.set(at, new GraphNode(x.id(), x.kind(), 1, x.x(), x.y(), x.inputs(), pr, Map.of())); }
                    case 4 -> { Map<String, UiValue> in = new HashMap<>(x.inputs()); in.put(pick(new String[]{"value", "a", "ghost", "exec", "then"}), literal(PortType.ANY)); ns.set(at, new GraphNode(x.id(), x.kind(), 1, x.x(), x.y(), in, x.props(), Map.of())); }
                    case 5 -> { if (e != null) es.remove(e); }
                    case 6 -> es.add(new GraphEdge(x.id(), "then", pick(ns).id(), "exec", Map.of()));
                    case 7 -> es.add(new GraphEdge(x.id(), pick(new String[]{"value", "result", "exec", "zz"}), pick(ns).id(), pick(new String[]{"value", "a", "then", "zz"}), Map.of()));
                    case 8 -> { if (e != null) es.add(new GraphEdge(e.fromNode(), e.fromPort(), pick(ns).id(), e.toPort(), Map.of())); }
                    case 9 -> { if (e != null) es.add(new GraphEdge(pick(ns).id(), e.fromPort(), e.toNode(), e.toPort(), Map.of())); }
                    case 10 -> { if (e != null) es.add(new GraphEdge(e.toNode(), e.toPort(), e.fromNode(), e.fromPort(), Map.of())); }
                    case 11 -> es.add(new GraphEdge("gone", "then", x.id(), "exec", Map.of()));
                    default -> ns.set(at, new GraphNode(pick(new String[]{"knöten", "\uD83D\uDE00n", "end", "a b"}), x.kind(), 1, x.x(), x.y(), x.inputs(), x.props(), Map.of()));
                }
                List<GraphVariable> vs = new ArrayList<>(g.variables());
                if (p(0.05)) vs.add(new GraphVariable("not a name", ValueType.INT, null, Map.of()));
                if (p(0.05) && !vs.isEmpty()) vs.removeFirst();
                if (inFn) {
                    List<GraphPort> in = new ArrayList<>(f.inputs()), out = new ArrayList<>(f.outputs());
                    if (p(0.2)) in.add(new GraphPort(pick(NAMES), pick(new String[]{"int", "exec", "weird", "any"}), Map.of()));
                    if (p(0.2)) out.add(new GraphPort(pick(NAMES), pick(new String[]{"int", "exec", "weird"}), Map.of()));
                    List<GraphFunction> fs = new ArrayList<>();
                    for (GraphFunction o : g.functions()) fs.add(o == f ? new GraphFunction(f.id(), in, out, ns, es, Map.of()) : o);
                    g = new UiGraph(g.id(), vs, g.nodes(), g.edges(), fs, Map.of());
                } else g = new UiGraph(g.id(), vs, ns, es, g.functions(), Map.of());
            }
            return g;
        }
    }

    // ── edits ──
    static final List<Object> SESSIONS = new ArrayList<>();
    static final Map<String, Integer> EDITS = new TreeMap<>();
    static int unchanged, refused;

    static final class Session {
        final Random r;
        final GraphEditor e;
        final Gen gen;
        final List<Object> steps = new ArrayList<>();
        final int scene;
        Session(long seed, int scene, UiGraph start) {
            r = new Random(seed);
            this.scene = scene;
            Scene s = SCENES.get(scene);
            gen = new Gen(seed, s.env(), 0.05);
            gen.skeleton = start;
            e = GraphEditor.open(s.doc.withGraph(start), start.id(), s.source());
        }
        String body() {
            List<GraphFunction> f = e.graph().functions();
            return f.isEmpty() || r.nextInt(3) > 0 ? "" : f.get(r.nextInt(f.size())).id();
        }
        String node(String b) { List<GraphNode> n = e.nodes(b); return n.isEmpty() || r.nextInt(40) == 0 ? "ghost" : n.get(r.nextInt(n.size())).id(); }
        List<String> some(String b) { return e.nodes(b).stream().map(GraphNode::id).filter(x -> r.nextInt(3) == 0).toList(); }
        String port(String b, String n) {
            List<PortSpec> all = new ArrayList<>(e.ports(b, n).inputs());
            all.addAll(e.ports(b, n).outputs());
            return all.isEmpty() || r.nextInt(20) == 0 ? "zz" : all.get(r.nextInt(all.size())).name();
        }
        double at() { return Math.round((r.nextDouble() * 3000 - 1000) * 4) / 4.0; }
        String var() { var v = e.graph().variables(); return v.isEmpty() ? "none" : v.get(r.nextInt(v.size())).name(); }
        String fun() { var v = e.graph().functions(); return v.isEmpty() ? "none" : v.get(r.nextInt(v.size())).id(); }
        String comment() { var v = e.layout().comments(); return v.isEmpty() ? null : v.get(r.nextInt(v.size())).id(); }
        static Object portsArg(List<GraphPort> l) { return l.stream().map(p -> map("name", p.name(), "type", p.type())).toList(); }
        List<GraphPort> signature(double exec) {
            gen.r.setSeed(r.nextLong());
            return gen.randomPorts(3, exec).stream().map(q -> new GraphPort(q.name(), q.type().wire(), Map.of())).toList();
        }

        void step() {
            String b = body(), n = node(b), m = node(b);
            List<String> ids = some(b);
            List<Object> args;
            java.util.concurrent.Callable<Object> run;
            String op;
            gen.r.setSeed(r.nextLong());
            switch (r.nextInt(42)) {
                case 0, 1, 2, 3 -> {
                    NodeKind k = gen.pick(NodeKinds.all());
                    String kind = r.nextInt(30) == 0 ? "game:un-known.thing-x" : k.id();
                    Map<String, UiValue> props = new LinkedHashMap<>();
                    gen.skeleton = e.graph();
                    gen.fn = null;
                    for (PropSpec s : k.props()) if (gen.p(0.7)) { UiValue v = gen.prop(s, props); if (v != null) props.put(s.name(), v); }
                    double x = at(), y = at();
                    op = "add_node"; args = list(b, kind, props, x, y); run = () -> e.addNode(b, kind, props, x, y);
                }
                case 4 -> { op = "remove_nodes"; args = list(b, ids); run = () -> { e.removeNodes(b, ids); return null; }; }
                case 5, 6 -> { double x = at(), y = at(); op = "move_nodes"; args = list(b, ids, x, y); run = () -> { e.moveNodes(b, ids, x, y, null); return null; }; }
                case 7 -> { double x = at() * 1e4, y = at(); op = "place_node"; args = list(b, n, x, y); run = () -> { e.placeNode(b, n, x, y); return null; }; }
                case 8, 9 -> {
                    NodeKind k = e.kind(b, n);
                    PropSpec s = k == null || k.props().isEmpty() ? null : gen.pick(k.props());
                    String name = s == null ? "extra" : s.name();
                    gen.skeleton = e.graph();
                    UiValue v = r.nextInt(5) == 0 ? null : s == null ? UiValue.of(1) : gen.prop(s, new HashMap<>());
                    op = "set_prop"; args = v == null ? list(b, n, name) : list(b, n, name, v); run = () -> { e.setProp(b, n, name, v); return null; };
                }
                case 10, 11 -> {
                    String p = port(b, n);
                    UiValue v = r.nextInt(5) == 0 ? null : gen.literal(PortType.ANY);
                    op = "set_input"; args = v == null ? list(b, n, p) : list(b, n, p, v); run = () -> { e.setInput(b, n, p, v); return null; };
                }
                case 12 -> { op = "arrange"; args = list(b); run = () -> { e.arrange(b); return null; }; }
                case 13, 14, 15, 16, 17, 18 -> {
                    String p = port(b, n), q = port(b, m);
                    for (int i = 0; i < 12 && e.canConnect(b, n, p, m, q) != null; i++) { p = port(b, n); q = port(b, m); }
                    String p1 = p, q1 = q;
                    op = "connect"; args = list(b, n, p, m, q); run = () -> e.connect(b, n, p1, m, q1);
                }
                case 19 -> {
                    List<GraphEdge> es = e.edges(b);
                    if (es.isEmpty()) return;
                    GraphEdge x = es.get(r.nextInt(es.size()));
                    op = "disconnect"; args = list(b, map("fromNode", x.fromNode(), "fromPort", x.fromPort(), "toNode", x.toNode(), "toPort", x.toPort())); run = () -> { e.disconnect(b, x); return null; };
                }
                case 20 -> { String p = port(b, n); op = "disconnect_port"; args = list(b, n, p); run = () -> { e.disconnectPort(b, n, p); return null; }; }
                case 21, 22 -> {
                    boolean set = r.nextInt(3) == 0;
                    String name = set ? var() : gen.pick(Gen.NAMES) + r.nextInt(4);
                    ValueType t = ValueType.values()[r.nextInt(8)];
                    UiValue d = r.nextBoolean() ? null : gen.literal(PortType.of(t));
                    op = set ? "set_variable" : "add_variable"; args = list(map("name", name, "type", t.wire(), "default", d));
                    run = () -> { if (set) e.setVariable(name, t, d); else e.addVariable(name, t, d); return null; };
                }
                case 23 -> { String v = var(); op = "remove_variable"; args = list(v); run = () -> { e.removeVariable(v); return null; }; }
                case 24 -> { String v = var(), to = "renamed" + r.nextInt(5); op = "rename_variable"; args = list(v, to); run = () -> { e.renameVariable(v, to); return null; }; }
                case 25, 26 -> {
                    boolean set = r.nextBoolean();
                    String id = set ? fun() : "fn" + r.nextInt(6);
                    List<GraphPort> in = signature(0.3), out = signature(0.3);
                    op = set ? "set_signature" : "add_function"; args = list(id, portsArg(in), portsArg(out));
                    run = () -> { if (set) e.setSignature(id, in, out); else e.addFunction(id, in, out); return null; };
                }
                case 27 -> { if (r.nextInt(3) > 0) return; String f = fun(); op = "remove_function"; args = list(f); run = () -> { e.removeFunction(f); return null; }; }
                case 28 -> { String f = fun(), to = "other-" + r.nextInt(5); op = "rename_function"; args = list(f, to); run = () -> { e.renameFunction(f, to); return null; }; }
                case 29 -> { double x = at(), y = at(), w = at(), h = at(); op = "add_comment"; args = list(b, x, y, w, h, "note é"); run = () -> e.addComment(b, x, y, w, h, "note é"); }
                case 30, 38, 39, 40, 41 -> {
                    String c = comment();
                    if (c == null) return;
                    double x = at(), y = at(), w = at(), h = at();
                    if (r.nextInt(3) == 0) { op = "edit_comment"; args = list(c, x, y, w, h, "changed", "#112233"); run = () -> { e.editComment(c, x, y, w, h, "changed", "#112233", null); return null; }; }
                    else if (r.nextInt(3) == 0) { op = "remove_comment"; args = list(c); run = () -> { e.removeComment(c); return null; }; }
                    else { op = "move_comment"; args = list(c, x, y); run = () -> { e.moveComment(c, x, y, null); return null; }; }
                }
                case 31 -> { List<String> twice = new ArrayList<>(ids); twice.addAll(ids); op = "group"; args = list(b, twice, "title"); run = () -> e.group(b, twice, "title"); }
                case 32 -> {
                    var gs = e.layout().groups();
                    String g = gs.isEmpty() || r.nextBoolean() ? "group_9" : gs.get(0).id();
                    op = "ungroup"; args = list(g); run = () -> { e.ungroup(g); return null; };
                }
                case 33 -> { String clip = r.nextInt(6) == 0 ? "{\"id\":\"omui-graph-clip\",\"nodes\":[{\"id\":1}]}" : e.copy(body(), some("")); double x = at(), y = at(); op = "paste"; args = list(b, clip, x, y); run = () -> e.paste(b, clip, x, y); }
                case 34 -> { op = "duplicate"; args = list(b, ids); run = () -> e.duplicate(b, ids); }
                case 35 -> {
                    String q = gen.pick(new String[]{"", "set", "VAR", "get  s", "lua score", " text ", "zzz", "fun", "a"});
                    op = "palette"; args = list(b, q);
                    run = () -> e.palette(b, q).stream().map(p -> map("kind", p.kind(), "title", p.title(), "category", p.category(), "doc", p.doc(), "props", new TreeMap<>(p.props()))).toList();
                }
                case 36 -> {
                    NodeKind k = e.kind(b, n);
                    String p = k == null || k.props().isEmpty() ? "none" : gen.pick(k.props()).name();
                    op = "options"; args = list(b, n, p); run = () -> e.options(b, n, p);
                }
                default -> {
                    switch (r.nextInt(3)) {
                        case 0 -> { op = "targets"; args = list(b, n); run = () -> e.elementTargets(b, n); }
                        case 1 -> { String el = gen.pick(gen.env.elements()).path(); op = "nodes_targeting"; args = list(el); run = () -> e.nodesTargeting(el).stream().map(Arrays::asList).toList(); }
                        default -> { op = "copy"; args = list(b, ids); run = () -> e.copy(b, ids); }
                    }
                }
            }
            OmuiArchive before = e.document();
            Map<String, Object> s = map("op", op, "args", args);
            try {
                Object answer = run.call();
                if (answer != null && !(answer instanceof Collection<?> c && c.isEmpty())) s.put("answer", answer);
            } catch (IllegalArgumentException x) {
                s.put("error", x.getMessage());
                refused++;
            } catch (Exception x) {
                throw new RuntimeException(op, x);
            }
            EDITS.merge(op, 1, Integer::sum);
            if (e.document() != before) {
                s.put("label", e.undoLabel());
                s.put("sha", sha(e.graph()));
                UiBytes l = e.document().editor().get(GraphLayout.entry(e.graphId()));
                UiBytes was = before.editor().get(GraphLayout.entry(e.graphId()));
                if (l != null && !l.equals(was)) s.put("layout", new String(l.toArray(), StandardCharsets.UTF_8));
                if (l == null && was != null) s.put("layout", "");
            } else unchanged++;
            steps.add(s);
        }
        void run(int count) {
            Object start = GraphCodec.write(e.graph());
            for (int i = 0; i < count; i++) step();
            SESSIONS.add(map("scene", scene, "graph", start, "steps", steps, "end", GraphCodec.write(e.graph())));
        }
    }

    // ── Lua sources ──
    static String luaSource(Random r) {
        String[] lines = {"local M = {}", "", "  ", "--- Formats a score.", "---   more  text ", "---@param a integer how many", "---@param b? string", "---@param  c table<string, integer> the map", "---@param d {x: number}[] ds",
            "---@param e nil|boolean", "---@param f string|nil doc here", "---@param nospace", "---@return string text the text", "---@return number", "---@return integer?", "---@return Foo[] items", "---@return  boolean ok",
            "---@return { x: number } pos where it is", "---@async", "---@asynchronous", "---@return string 5 apples", "-- plain comment", "function M.go(a, b)", "function M.go2 ( a , b , c ) return end", "M.set = function(d, e)", "  function M.inner(f)",
            "function best()", "function best2(a, ...)", "local function hidden(a)", "function M:method(a)", "function Other.x(a)", "function M.on_open(ui)", "function update(dt)", "function M.multi(", "  a, b)", "M.a.b = function(a)", "end", "return M", "return M ;",
            "return { }", "function M . spaced(a)", "function\tM.tabbed(a,b)", "x = 3", "function M.2bad()", "functionM.x()", "---", "---@param g INT a", "---@return any|nil v"};
        StringBuilder sb = new StringBuilder();
        for (int i = 6 + r.nextInt(30); i > 0; i--) sb.append(lines[r.nextInt(lines.length)]).append(r.nextInt(9) == 0 ? "\r\n" : "\n");
        return sb.append(r.nextInt(4) > 0 ? "return M" : "return N").append(r.nextBoolean() ? "\n" : "").toString();
    }

    public static void main(String[] a) throws Exception {
        Path engine = Path.of(a[0]);
        // Scenes.
        OmuiArchive knob = GraphSamples.knob();
        UiDocument.ComponentDef panelDef = new UiDocument.ComponentDef(List.of(), List.of(new UiDocument.EventDef("closed", List.of(), Map.of()),
            new UiDocument.EventDef("moved", List.of(new UiDocument.Param("x", ValueType.NUMBER, null, Map.of()), new UiDocument.Param("na-me", ValueType.STRING, UiValue.of("none"), Map.of())), Map.of())), List.of(), Map.of());
        OmuiArchive panel = UiDocs.component("t:ui/panel", UiDocs.box("proot").kids(UiDocs.inst("k", "t:ui/knob", Map.of()), UiDocs.inst("again", "t:ui/panel", Map.of()), UiDocs.label("title", "x")), panelDef);
        OmuiArchive plain = UiDocs.component("t:ui/plain", UiDocs.box("root").kids(UiDocs.label("l", "x")), null);
        Map<String, OmuiArchive> comps = Map.of("t:ui/knob", knob, "t:ui/panel", panel, "t:ui/plain", plain);
        OmuiArchive rich = UiDocs.screen("t:ui/rich", UiDocs.box("root").kids(UiDocs.node("go", "Button"), UiDocs.label("out", "-"), UiDocs.inst("knob", "t:ui/knob", Map.of()),
            UiDocs.inst("panel", "t:ui/panel", Map.of(), List.of(), Map.of("body", List.of(UiDocs.label("slotted", "s")))), UiDocs.inst("plain", "t:ui/plain", Map.of()), UiDocs.inst("lost", "t:ui/lost", Map.of())));
        UiDocument rd = rich.document();
        String util = "local U = {}\n--- Doubles.\n---@param n number\n---@return number twice\nfunction U.double(n) return n * 2 end\n---@async\n---@return boolean ok\nfunction U.ask() end\nreturn U\n";
        String shared = "local T = {}\n---@param s string\n---@param opts table?\n---@return string\nfunction T.trim(s, opts) end\nreturn T";
        rich = rich.withDocument(new UiDocument(rd.root(), rd.styleSheets(), "main", rd.component(), rd.unknown())).withScript("main", GraphSamples.BRIDGE_CODE).withScript("lib/util", util)
            .withAnimation(new UiAnimationClip("open", 0.5, UiAnimationClip.LoopMode.ONCE, List.of(), List.of(), Map.of()))
            .withAnimation(new UiAnimationClip("shake", 1, UiAnimationClip.LoopMode.LOOP, List.of(), List.of(), Map.of()))
            .withStateMachine(new UiStateMachine("menu", UiStateMachine.Driver.MANUAL, null, "idle", List.of(new UiStateMachine.MachineState("idle", null, Map.of()), new UiStateMachine.MachineState("open", "open", Map.of())), List.of(), Map.of()))
            .withDependencies(new OmuiArchive.UiDependencies(List.of(UiDependency.shared("t:lib/text", UiDependency.Kind.SCRIPT, "0".repeat(64), 3, "lib/text.lua"), UiDependency.shared("t:lib/gone", UiDependency.Kind.SCRIPT, "0".repeat(64), 3, "lib/gone.lua"),
                UiDependency.shared("t:ui/knob", UiDependency.Kind.COMPONENT, "0".repeat(64), 3, "k.omui"), UiDependency.shared("t:ui/panel", UiDependency.Kind.COMPONENT, "0".repeat(64), 3, "p.omui"),
                UiDependency.shared("t:ui/plain", UiDependency.Kind.COMPONENT, "0".repeat(64), 3, "q.omui"), UiDependency.shared("t:ui/lost", UiDependency.Kind.COMPONENT, "0".repeat(64), 3, "l.omui")), Map.of()));
        Map<String, GraphSamples.Sample> samples = GraphSamples.all();
        int screen = scene("screen", GraphSamples.screenDoc().withGraph(samples.get("counter").graph()).withGraph(samples.get("flow").graph()), Map.of(), Map.of());
        int bridge = scene("bridge", samples.get("bridge").env().document(), Map.of("t:ui/knob", knob), Map.of());
        int own = scene("knob", knob, Map.of(), Map.of());
        int richScene = scene("rich", rich, comps, Map.of("t:lib/text", shared));
        scene("broken", GraphSamples.screenDoc().withGraph(GraphDerivedTest.broken()).withGraph(samples.get("flow").graph()), Map.of(), Map.of());
        try (Stream<Path> files = Files.walk(engine.getParent())) {
            for (Path f : files.filter(x -> x.toString().endsWith(".omui") && Files.isRegularFile(x) && !x.toString().contains("/target/") && !x.toString().contains("/build/")).sorted().toList()) {
                try {
                    OmuiArchive doc = OmuiReader.read(Files.readAllBytes(f)).archive();
                    scene(f.getFileName().toString(), doc, Map.of(), Map.of());
                } catch (Exception e) { System.out.println("skipped " + f + ": " + e.getMessage()); }
            }
        }
        // Graphs: the samples, those in documents, random ones, broken ones.
        graph(screen, samples.get("counter").graph());
        graph(screen, samples.get("functions").graph());
        graph(screen, samples.get("flow").graph());
        graph(bridge, samples.get("bridge").graph());
        graph(own, samples.get("component").graph());
        graph(screen, GraphDerivedTest.broken());
        for (int i = 0; i < SCENES.size(); i++) for (UiGraph g : SCENES.get(i).doc.graphs().values()) graph(i, g);
        for (UiGraph g : big()) graph(screen, g);
        int[] in = {screen, bridge, own, richScene, richScene, richScene};
        List<UiGraph> starts = new ArrayList<>();
        List<Integer> startScene = new ArrayList<>();
        for (int i = 0; i < (a.length > 2 ? Integer.parseInt(a[2]) : 640); i++) {
            int s = in[i % in.length];
            Gen gen = new Gen(i, SCENES.get(s).env(), i % 3 == 0 ? 0.03 : 0);
            UiGraph g = gen.build(1 + i % 3, 2 + i % 6);
            boolean ok = GraphCompiler.compile(g, SCENES.get(s).env(), false).ok();
            if (ok || i % 5 == 0) graph(s, g);
            if (i % 3 == 0) graph(s, gen.mutate(g));
            if (i % 4 == 0) { starts.add(g); startScene.add(s); }
        }
        for (int i = 0; i < starts.size(); i++) new Session(1000 + i, startScene.get(i), starts.get(i)).run(28);
        // Text.
        Random r = new Random(7);
        List<Object> numbers = new ArrayList<>(), strings = new ArrayList<>(), signatures = new ArrayList<>();
        for (int i = 0; i < 1500; i++) {
            double d = switch (i % 5) { case 0 -> r.nextInt(2000) / 8.0 - 100; case 1 -> Double.longBitsToDouble(r.nextLong()); case 2 -> r.nextGaussian() * Math.pow(10, r.nextInt(30) - 12); case 3 -> r.nextInt(100000) / Math.pow(10, r.nextInt(12)); default -> r.nextLong(); };
            if (Double.isFinite(d)) numbers.add(list(d, LuaText.literal(UiValue.of(d))));
        }
        for (String s : List.of("", "a\u0000b\u0007\u001f\u007f", "é\uD83D\uDE00", "\"\\\r\n\t'")) strings.add(list(s, LuaText.quote(s)));
        List<String> sources = new ArrayList<>();
        // What the Java test of the signatures read.
        var blocks = java.util.regex.Pattern.compile("\"\"\"\\n(.*?)\"\"\"", java.util.regex.Pattern.DOTALL).matcher(Files.readString(Path.of("LuaSignaturesTest.java")));
        while (blocks.find()) sources.add(blocks.group(1).stripIndent().translateEscapes());
        System.out.println("test sources " + sources.size());
        for (int i = 0; i < 400; i++) sources.add(luaSource(new Random(i)));
        for (int i = 0; i < sources.size(); i++) {
            String src = sources.get(i);
            signatures.add(list(i % 3 == 0 ? "" : "mod", src, LuaSignatures.parse(i % 3 == 0 ? "" : "mod", src).stream().map(GraphRecorder::fn).toList()));
        }
        Map<String, Object> assign = new LinkedHashMap<>();
        for (PortType f : PortType.values()) { Map<String, Object> row = new LinkedHashMap<>(); for (PortType t : PortType.values()) row.put(t.wire(), t.accepts(f).name()); assign.put(f.wire(), row); }

        Map<String, UiBytes> parts = new TreeMap<>();
        Map<String, Object> all = map("text", map("kinds", NodeKinds.all().stream().map(GraphRecorder::kind).toList(), "assign", assign, "numbers", numbers, "strings", strings, "signatures", signatures),
            "scenes", SCENES.stream().map(GraphRecorder::record).toList(), "graphs", GRAPHS, "sessions", SESSIONS);
        all.forEach((k, v) -> { ByteArrayOutputStream o = new ByteArrayOutputStream(); enc(o, v); parts.put(k + ".bin", UiBytes.copyOf(o.toByteArray())); System.out.println(k + " " + o.size()); });
        ByteArrayOutputStream packed = new ByteArrayOutputStream();
        try (java.util.zip.ZipOutputStream z = new java.util.zip.ZipOutputStream(packed)) {
            z.setLevel(9);
            for (var e : parts.entrySet()) { java.util.zip.ZipEntry x = new java.util.zip.ZipEntry(e.getKey()); x.setTimeLocal(java.time.LocalDateTime.of(2026, 1, 1, 0, 0)); z.putNextEntry(x); z.write(e.getValue().toArray()); z.closeEntry(); }
        }
        byte[] zip = packed.toByteArray();
        Files.createDirectories(Path.of(a[1]).getParent());
        Files.write(Path.of(a[1]), zip);
        System.out.println("zip " + zip.length + ", graphs " + GRAPHS.size() + " (compile " + compiled + ", broken " + broken + ", Lua chars " + lua + "), sessions " + SESSIONS.size() + ", edits " + EDITS.values().stream().mapToInt(x -> x).sum()
            + " (no change " + unchanged + ", refused " + refused + ") " + EDITS);
        for (var c : GraphDiagnostic.Code.values()) System.out.print(c + "=" + codes[c.ordinal()] + " ");
        System.out.println();
    }

    /** Past the 120 locals of a unit and of the chunk, with many blocks in the order of a grown hash map. */
    static List<UiGraph> big() {
        GraphBuilder many = new GraphBuilder("many");
        for (int i = 0; i < 130; i++) many.var("var" + i, ValueType.INT, i);
        many.node("open", "ui:event.open");
        String at = "open.then";
        for (int i = 0; i < 125; i++) {
            many.node("ask-" + i, "ui:action.invoke", "action", "t:a.b").link(at, "ask-" + i + ".exec").node("log" + i, "ui:log").link("ask-" + i + ".then", "log" + i + ".exec").link("ask-" + i + ".ok", "log" + i + ".message");
            at = "log" + i + ".then";
        }
        GraphBuilder joins = new GraphBuilder("joins");
        joins.node("open", "ui:event.open");
        String from = "open.then";
        for (int i = 0; i < 60; i++) {
            joins.node("br" + i, "ui:flow.branch").link(from, "br" + i + ".exec").node("set_" + i, "ui:element.set-text", "target", "status", "=text", "t" + i)
                .link("br" + i + ".true", "set_" + i + ".exec").link("br" + i + ".false", "set_" + i + ".exec");
            from = "set_" + i + ".then";
        }
        List<UiGraph> out = new ArrayList<>(List.of(many.build(), joins.build()));
        for (int n : new int[]{120, 121}) {  // the most that are locals, and one more
            GraphBuilder edge = new GraphBuilder("edge" + n).node("open", "ui:event.open");
            for (int i = 0; i < n; i++) edge.var("v" + i, ValueType.BOOL, null);
            String to = "open.then";
            for (int i = 0; i < n; i++) {
                edge.node("a" + i, "ui:action.invoke", "action", "t:a").link(to, "a" + i + ".exec").node("l" + i, "ui:log").link("a" + i + ".then", "l" + i + ".exec").link("a" + i + ".ok", "l" + i + ".message");
                to = "l" + i + ".then";
            }
            out.add(edge.build());
        }
        return out;
    }
}
