package com.openmason.engine.ui.graph.edit;

import com.openmason.engine.format.omui.OmuiArchive;
import com.openmason.engine.format.omui.OmuiFormat;
import com.openmason.engine.format.omui.UiBytes;
import com.openmason.engine.format.omui.UiGraph;
import com.openmason.engine.format.omui.UiGraph.GraphEdge;
import com.openmason.engine.format.omui.UiGraph.GraphFunction;
import com.openmason.engine.format.omui.UiGraph.GraphNode;
import com.openmason.engine.format.omui.UiGraph.GraphPort;
import com.openmason.engine.format.omui.UiGraph.GraphVariable;
import com.openmason.engine.format.omui.UiValue;
import com.openmason.engine.format.omui.ValueType;
import com.openmason.engine.format.omui.io.NativeAuthor;
import com.openmason.engine.format.omui.io.WireTypes;
import com.openmason.engine.ui.graph.CompiledGraph;
import com.openmason.engine.ui.graph.DocumentEnvironment;
import com.openmason.engine.ui.graph.GraphCompiler;
import com.openmason.engine.ui.graph.GraphDiagnostic;
import com.openmason.engine.ui.graph.GraphEnvironment;
import com.openmason.engine.ui.graph.KindContext;
import com.openmason.engine.ui.graph.NodeKind;
import com.openmason.engine.ui.graph.NodeKinds;
import com.openmason.engine.ui.graph.NodePorts;
import com.openmason.engine.ui.graph.PortType;
import com.openmason.engine.ui.runtime.UiDocumentSource;

import java.lang.reflect.Type;
import java.util.ArrayDeque;
import java.util.Arrays;
import java.util.Collection;
import java.util.Comparator;
import java.util.Deque;
import java.util.HashMap;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.Objects;

/**
 * Headless editing of one behavior graph inside its document (#291): the model behind the Open
 * Mason graph editor, usable from tests and automation without a UI. The edits themselves are the native authoring
 * core's ({@code graph_editor}); this keeps the document around the graph and its history.
 *
 * <p>Every edit is one undoable step on the whole archive (graph, its layout entry and, for
 * "Convert to script", the new module); consecutive moves with the same drag token merge into
 * one step. The graph is always the canonical source: the editor never touches generated code.
 * {@link #diagnostics()} re-validates against the document after each change, so broken links,
 * missing elements and cycles show while editing, located at their nodes.
 *
 * <p>Bodies are addressed by function id: {@code ""} is the event graph.
 */
public final class GraphEditor {

    private static final Type PALETTE = WireTypes.list(PaletteEntry.class);
    private static final Type TEXT_ROWS = WireTypes.list(WireTypes.TEXTS);
    private static final int HISTORY = 200;

    /** One undoable change; it remembers which graph was open before and after it. */
    private record Step(String label, OmuiArchive before, OmuiArchive after, String merge, String graphBefore,
                        String graphAfter) {
    }

    /**
     * What an edit answered, and when it did something the graph and, if it touches them, the annotations.
     *
     * @param layout the annotations' JSON, null for none; only counts when {@code annotated}
     */
    private record Edited(UiValue answer, String label, UiGraph graph, boolean annotated, UiBytes layout) {
    }

    private String graphId;
    private final UiDocumentSource source;
    private OmuiArchive doc;
    private OmuiArchive saved;
    private final Deque<Step> undo = new ArrayDeque<>();
    private final Deque<Step> redo = new ArrayDeque<>();
    private GraphEnvironment env;
    private Object envKey;
    private List<GraphDiagnostic> diagnostics;
    private UiGraph diagnosed;
    /** Resolved ports by body and node, of {@link #resolved}. */
    private final Map<String, Map<String, NodePorts>> ports = new HashMap<>();
    private UiGraph resolved;
    private GraphLayout layout = GraphLayout.EMPTY;
    private UiBytes layoutJson;

    private GraphEditor(OmuiArchive doc, String graphId, UiDocumentSource source) {
        this.doc = doc;
        this.saved = doc;
        this.graphId = graphId;
        this.source = source == null ? UiDocumentSource.EMPTY : source;
    }

    /**
     * Edits {@code graphId} of {@code doc}, creating an empty graph when there is none (the
     * creation is not an undo step: it is the editor's starting point).
     *
     * @param source components and shared scripts, for signals, element paths and Lua signatures
     */
    public static GraphEditor open(OmuiArchive doc, String graphId, UiDocumentSource source) {
        Objects.requireNonNull(doc, "doc");
        if (!OmuiFormat.PART_ID.matcher(graphId).matches()) {
            throw new IllegalArgumentException("'" + graphId + "' is not a part id (lowercase, digits, _ - /)");
        }
        OmuiArchive start = doc.graphs().containsKey(graphId) ? doc
            : doc.withGraph(new UiGraph(graphId, List.of(), List.of(), List.of(), List.of(), Map.of()));
        GraphEditor e = new GraphEditor(start, graphId, source);
        e.saved = doc;
        return e;
    }

    // ── state ───────────────────────────────────────────────────────────────

    public String graphId() {
        return graphId;
    }

    /** The document with every edit applied: save this. */
    public OmuiArchive document() {
        return doc;
    }

    public UiGraph graph() {
        return doc.graphs().get(graphId);
    }

    public GraphLayout layout() {
        UiBytes json = doc.editor().get(GraphLayout.entry(graphId));
        if (json != layoutJson) {
            layout = json == null ? GraphLayout.EMPTY : NativeAuthor.ask(GraphLayout.class, "graph_layout", json);
            layoutJson = json;
        }
        return layout;
    }

    public boolean dirty() {
        return doc != saved;
    }

    /** The current document was written; {@link #dirty()} is false until the next edit. */
    public void markSaved() {
        saved = doc;
    }

    /** Replaces the document from outside (a reload) and clears the history. */
    public void reset(OmuiArchive newDoc) {
        doc = newDoc.graphs().containsKey(graphId) ? newDoc
            : newDoc.withGraph(new UiGraph(graphId, List.of(), List.of(), List.of(), List.of(), Map.of()));
        saved = newDoc;
        undo.clear();
        redo.clear();
        diagnostics = null;
        env = null;
    }

    public GraphEnvironment environment() {
        Object key = List.of(doc.document(), doc.scripts(), doc.dependencies());
        if (env == null || !key.equals(envKey)) {
            env = DocumentEnvironment.of(doc, source);
            envKey = key;
            resolved = null;
        }
        return env;
    }

    /** Problems of the current graph, errors first (re-validated after each edit). */
    public List<GraphDiagnostic> diagnostics() {
        if (diagnostics == null || diagnosed != graph()) {
            diagnosed = graph();
            diagnostics = GraphCompiler.validate(diagnosed, environment()).stream()
                .sorted(Comparator.comparing(GraphDiagnostic::severity).reversed()).toList();
        }
        return diagnostics;
    }

    /** Diagnostics of one node (for badges on the canvas). */
    public List<GraphDiagnostic> diagnostics(String function, String nodeId) {
        return diagnostics().stream().filter(d -> d.function().equals(function) && d.node().equals(nodeId)).toList();
    }

    // ── undo ────────────────────────────────────────────────────────────────

    public boolean canUndo() {
        return !undo.isEmpty();
    }

    public boolean canRedo() {
        return !redo.isEmpty();
    }

    /** Label of the step {@link #undo()} would revert, or null. */
    public String undoLabel() {
        return undo.isEmpty() ? null : undo.peek().label();
    }

    public String redoLabel() {
        return redo.isEmpty() ? null : redo.peek().label();
    }

    /** Reverts the last step and returns to the graph it was made in. */
    public boolean undo() {
        Step s = undo.poll();
        if (s == null) {
            return false;
        }
        doc = s.before();
        graphId = doc.graphs().containsKey(s.graphBefore()) ? s.graphBefore() : graphId;
        redo.push(s);
        return true;
    }

    public boolean redo() {
        Step s = redo.poll();
        if (s == null) {
            return false;
        }
        doc = s.after();
        graphId = doc.graphs().containsKey(s.graphAfter()) ? s.graphAfter() : graphId;
        undo.push(s);
        return true;
    }

    /** The document's graphs, by id. */
    public List<String> graphIds() {
        return List.copyOf(doc.graphs().keySet());
    }

    /**
     * Edits another graph of the same document, keeping one history for all of them (undo
     * returns to the graph a step was made in) and the dirty state against the last save. A
     * graph that does not exist yet is created as an undoable step.
     */
    public void switchGraph(String id) {
        if (!OmuiFormat.PART_ID.matcher(id).matches()) {
            throw new IllegalArgumentException("'" + id + "' is not a part id (lowercase, digits, _ - /)");
        }
        endDrag();
        if (!doc.graphs().containsKey(id)) {
            apply("New graph " + id, doc.withGraph(new UiGraph(id, List.of(), List.of(), List.of(), List.of(), Map.of())),
                null, id);
        }
        graphId = id;
    }

    /** Ends move merging: the next move starts a new undo step. */
    public void endDrag() {
        if (!undo.isEmpty() && undo.peek().merge() != null) {
            Step top = undo.pop();
            undo.push(new Step(top.label(), top.before(), top.after(), null, top.graphBefore(), top.graphAfter()));
        }
    }

    private void apply(String label, OmuiArchive next, String merge) {
        apply(label, next, merge, graphId);
    }

    private void apply(String label, OmuiArchive next, String merge, String graphAfter) {
        if (next.equals(doc)) {
            return;
        }
        Step top = undo.peek();
        if (merge != null && top != null && merge.equals(top.merge()) && graphId.equals(top.graphAfter())) {
            undo.pop();
            undo.push(new Step(label, top.before(), next, merge, top.graphBefore(), graphAfter));
        } else {
            undo.push(new Step(label, doc, next, merge, graphId, graphAfter));
            while (undo.size() > HISTORY) {
                undo.removeLast();
            }
        }
        redo.clear();
        doc = next;
    }

    /**
     * Runs a native edit and makes what it did a step.
     *
     * @param sees  what the graph sees, for edits that need ports; else null
     * @param merge steps with the same one become one, null never
     */
    private UiValue edit(String name, GraphEnvironment sees, String merge, Object... args) {
        Edited e = NativeAuthor.ask(Edited.class, "graph_edit", name, Arrays.asList(args), graph(), sees,
            doc.editor().get(GraphLayout.entry(graphId)));
        if (e.label() != null) {
            OmuiArchive next = doc.withGraph(e.graph());
            apply(e.label(), e.annotated() ? withLayout(next, e.layout()) : next, merge);
        }
        return e.answer();
    }

    private UiValue edit(String name, Object... args) {
        return edit(name, null, null, args);
    }

    /** A question about the graph. */
    private <T> T ask(Type type, String name, GraphEnvironment sees, Object... args) {
        return NativeAuthor.ask(type, "graph_ask", name, Arrays.asList(args), graph(), sees);
    }

    private OmuiArchive withLayout(OmuiArchive d, UiBytes json) {
        String entry = GraphLayout.entry(graphId);
        if (json != null) {
            return d.withEditorEntry(entry, json);
        }
        if (!d.editor().containsKey(entry)) {
            return d;
        }
        Map<String, UiBytes> editor = new LinkedHashMap<>(d.editor());
        editor.remove(entry);
        return new OmuiArchive(d.manifest(), d.document(), d.styles(), d.graphs(), d.animations(), d.stateMachines(),
            d.scripts(), d.dependencies(), d.assets(), editor, d.extraEntries());
    }

    private static String text(UiValue answer) {
        return answer instanceof UiValue.Str s ? s.value() : null;
    }

    private static List<String> texts(UiValue answer) {
        return ((UiValue.Arr) answer).items().stream().map(GraphEditor::text).toList();
    }

    // ── bodies ──────────────────────────────────────────────────────────────

    public List<GraphNode> nodes(String function) {
        GraphFunction f = fn(function);
        return f == null ? graph().nodes() : f.nodes();
    }

    public List<GraphEdge> edges(String function) {
        GraphFunction f = fn(function);
        return f == null ? graph().edges() : f.edges();
    }

    public GraphNode node(String function, String id) {
        for (GraphNode n : nodes(function)) {
            if (n.id().equals(id)) {
                return n;
            }
        }
        return null;
    }

    public KindContext context(String function) {
        return new KindContext(environment(), graph(), fn(function));
    }

    /** The node's kind, or null for an unknown kind. */
    public NodeKind kind(String function, String id) {
        GraphNode n = node(function, id);
        return n == null ? null : NodeKinds.get(n.kind());
    }

    /** Resolved ports (none for an unknown kind). */
    public NodePorts ports(String function, String id) {
        KindContext ctx = context(function);
        if (resolved != ctx.graph()) {
            ports.clear();
            resolved = ctx.graph();
        }
        return ports.computeIfAbsent(function == null ? "" : function, f -> NodeKind.ports(ctx, nodes(f)))
            .getOrDefault(id, NodePorts.NONE);
    }

    private GraphFunction fn(String function) {
        if (function == null || function.isEmpty()) {
            return null;
        }
        for (GraphFunction f : graph().functions()) {
            if (f.id().equals(function)) {
                return f;
            }
        }
        throw new IllegalArgumentException("graph " + graphId + " has no function " + function);
    }

    private static String body(String function) {
        return function == null ? "" : function;
    }

    // ── nodes ───────────────────────────────────────────────────────────────

    /** Adds a node of {@code kind} at (x, y) with initial properties; returns its id. */
    public String addNode(String function, String kind, Map<String, UiValue> props, double x, double y) {
        return text(edit("add_node", body(function), kind, props, x, y));
    }

    /** Adds the node a palette entry describes. */
    public String addNode(String function, PaletteEntry entry, double x, double y) {
        return addNode(function, entry.kind(), entry.props(), x, y);
    }

    /** Removes nodes and every link touching them (and their group memberships). */
    public void removeNodes(String function, Collection<String> ids) {
        edit("remove_nodes", body(function), ids);
    }

    /**
     * Moves nodes by (dx, dy). Calls sharing {@code dragToken} merge into one undo step (one
     * drag); null never merges.
     */
    public void moveNodes(String function, Collection<String> ids, double dx, double dy, String dragToken) {
        edit("move_nodes", null, dragToken == null ? null : "move:" + dragToken, body(function), ids, dx, dy);
    }

    /** Places one node exactly (inspector edits, auto-layout). */
    public void placeNode(String function, String id, double x, double y) {
        edit("place_node", body(function), id, x, y);
    }

    /** Sets ({@code value != null}) or removes a property. */
    public void setProp(String function, String id, String name, UiValue value) {
        set("set_prop", function, id, name, value);
    }

    /** Sets ({@code value != null}) or removes the literal of an unconnected input. */
    public void setInput(String function, String id, String port, UiValue value) {
        set("set_input", function, id, port, value);
    }

    private void set(String edit, String function, String id, String name, UiValue value) {
        if (value == null) {
            edit(edit, body(function), id, name);
        } else {
            edit(edit, body(function), id, name, value);
        }
    }

    /**
     * Lays a body out (one undo step): each event (or the function entry) gets a band, its
     * statements in columns by exec depth with branch arms stacked; the pure nodes a column
     * reads go below it; nodes no entry reaches go last. Annotations are left alone.
     */
    public void arrange(String function) {
        edit("arrange", environment(), null, body(function));
    }

    // ── links ───────────────────────────────────────────────────────────────

    /**
     * Why a link between two ports cannot exist, or null when it can. Either end may be the
     * output; the editor drags from whichever port the user grabbed.
     */
    public String canConnect(String function, String nodeA, String portA, String nodeB, String portB) {
        return ask(String.class, "link_problem", environment(), body(function), nodeA, portA, nodeB, portB);
    }

    /**
     * Links two ports (in either order). A data input keeps one link and an exec output one
     * link, so an existing one there is replaced.
     *
     * @return null when linked, else why not (nothing changes)
     */
    public String connect(String function, String nodeA, String portA, String nodeB, String portB) {
        return text(edit("connect", environment(), null, body(function), nodeA, portA, nodeB, portB));
    }

    public void disconnect(String function, GraphEdge edge) {
        edit("disconnect", body(function), edge);
    }

    /** Removes every link at one port. */
    public void disconnectPort(String function, String node, String port) {
        edit("disconnect_port", body(function), node, port);
    }

    // ── variables and functions ─────────────────────────────────────────────

    public void addVariable(String name, ValueType type, UiValue defaultValue) {
        edit("add_variable", new GraphVariable(name, type, defaultValue, Map.of()));
    }

    public void setVariable(String name, ValueType type, UiValue defaultValue) {
        edit("set_variable", new GraphVariable(name, type, defaultValue, Map.of()));
    }

    public void removeVariable(String name) {
        edit("remove_variable", name);
    }

    /** Renames a variable and every node that names it. */
    public void renameVariable(String from, String to) {
        edit("rename_variable", from, to);
    }

    /** Adds a function with its entry and return nodes. */
    public void addFunction(String id, List<GraphPort> inputs, List<GraphPort> outputs) {
        edit("add_function", id, inputs, outputs);
    }

    public void setSignature(String id, List<GraphPort> inputs, List<GraphPort> outputs) {
        edit("set_signature", id, inputs, outputs);
    }

    public void removeFunction(String id) {
        edit("remove_function", id);
    }

    /** Renames a function, its call nodes and its layout annotations. */
    public void renameFunction(String from, String to) {
        edit("rename_function", from, to);
    }

    // ── comments and groups ─────────────────────────────────────────────────

    public String addComment(String function, double x, double y, double width, double height, String text) {
        return text(edit("add_comment", body(function), x, y, width, height, text));
    }

    /** Replaces a comment's frame and text (one undo step; drags may pass a token to merge). */
    public void editComment(String id, double x, double y, double width, double height, String text, String color,
                            String dragToken) {
        edit("edit_comment", null, dragToken == null ? null : "comment:" + dragToken, id, x, y, width, height, text,
            color);
    }

    /** Moves a comment and the nodes inside its frame, as one drag. */
    public void moveComment(String id, double dx, double dy, String dragToken) {
        edit("move_comment", null, dragToken == null ? null : "comment:" + dragToken, id, dx, dy);
    }

    public void removeComment(String id) {
        edit("remove_comment", id);
    }

    public String group(String function, Collection<String> nodeIds, String title) {
        return text(edit("group", body(function), nodeIds, title));
    }

    public void ungroup(String id) {
        edit("ungroup", id);
    }

    /** The groups a node belongs to (selection expands to whole groups). */
    public List<GraphLayout.Group> groupsOf(String function, String nodeId) {
        String f = body(function);
        return layout().groups().stream().filter(g -> g.function().equals(f) && g.nodes().contains(nodeId)).toList();
    }

    // ── clipboard ───────────────────────────────────────────────────────────

    /** The selected nodes and the links among them, as clipboard text (canonical JSON). */
    public String copy(String function, Collection<String> ids) {
        return ask(String.class, "copy", null, body(function), ids);
    }

    /**
     * Pastes clipboard text with fresh node ids (links among the pasted nodes follow), its
     * top-left node at (x, y). Returns the new ids; unreadable text pastes nothing.
     */
    public List<String> paste(String function, String clip, double x, double y) {
        return texts(edit("paste", body(function), clip, x, y));
    }

    /** Copy + paste offset by (40, 40). */
    public List<String> duplicate(String function, Collection<String> ids) {
        return texts(edit("duplicate", body(function), ids));
    }

    // ── palette, pickers and references ─────────────────────────────────────

    /** Palette entries usable in {@code function}'s body that match {@code query}, best first. */
    public List<PaletteEntry> palette(String function, String query) {
        return ask(PALETTE, "palette", environment(), body(function), query);
    }

    /**
     * Values an inspector may offer for a property: element paths, variables, functions,
     * modules, clips, signals of the target, UI events, enum options, style properties. Empty
     * when the property is free text.
     */
    public List<String> options(String function, String nodeId, String prop) {
        return ask(WireTypes.TEXTS, "options", environment(), body(function), nodeId, prop);
    }

    /** Element paths a node targets ("jump to element"). */
    public List<String> elementTargets(String function, String nodeId) {
        return ask(WireTypes.TEXTS, "targets", null, body(function), nodeId);
    }

    /** {body, node} of every node that targets {@code elementPath} (the reverse jump, from the preview). */
    public List<String[]> nodesTargeting(String elementPath) {
        List<List<String>> rows = ask(TEXT_ROWS, "nodes_targeting", null, elementPath);
        return rows.stream().map(r -> r.toArray(String[]::new)).toList();
    }

    // ── code ────────────────────────────────────────────────────────────────

    /** The Lua the graph compiles to now (for the "Lua" view); null with errors. */
    public CompiledGraph compile(boolean debug) {
        return GraphCompiler.compile(graph(), environment(), debug);
    }

    /**
     * "Convert to script": copies the generated Lua into a new editable module
     * {@code scripts/<moduleId>.lua} (one undo step). The graph stays; it is still canonical
     * for its own code, and the copy is the author's from now on: its hooks are called from the code-behind.
     *
     * @return the graph's errors when it does not compile (nothing changes), else empty
     */
    public List<GraphDiagnostic> convertToScript(String moduleId) {
        if (!OmuiFormat.PART_ID.matcher(moduleId).matches()) {
            throw new IllegalArgumentException("'" + moduleId + "' is not a part id");
        }
        if (doc.scripts().containsKey(moduleId)) {
            throw new IllegalArgumentException("scripts/" + moduleId + ".lua exists");
        }
        CompiledGraph c = compile(false);
        if (!c.ok()) {
            return c.errors();
        }
        String script = NativeAuthor.ask(String.class, "graph_script", c);
        apply("Convert " + graphId + " to script", doc.withScript(moduleId, script), null);
        return List.of();
    }

    /** Port types as the inspector shows them ({@code exec}, {@code int}, ...). */
    public static String typeName(PortType t) {
        return t.wire();
    }
}
