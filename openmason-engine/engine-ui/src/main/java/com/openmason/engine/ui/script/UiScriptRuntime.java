package com.openmason.engine.ui.script;

import com.openmason.engine.format.omui.OmuiArchive;
import com.openmason.engine.format.omui.UiGraph;
import com.openmason.engine.format.omui.UiValue;
import com.openmason.engine.ui.graph.CompiledGraph;
import com.openmason.engine.ui.graph.DocumentEnvironment;
import com.openmason.engine.ui.graph.GraphCompiler;
import com.openmason.engine.ui.graph.GraphDiagnostic;
import com.openmason.engine.ui.graph.GraphEnvironment;
import com.openmason.engine.ui.graph.GraphInputs;
import com.openmason.engine.ui.runtime.UiDocumentInstance;
import com.openmason.engine.ui.runtime.UiDocumentSource;
import com.openmason.engine.ui.runtime.Wire;
import com.openmason.engine.ui.runtime.paint.UiDocumentView;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

/**
 * The Lua code-behind of one open document and its behaviour graphs (docs/ui-program/ui-scripting.md). Lua and the
 * {@code ui} API run natively, inside the document's frame and layout; this answers what only the host can (shared
 * modules, compiled graphs, {@link UiScriptServices}) and shows what scripts report. {@link UiScripts} opens it.
 */
public final class UiScriptRuntime implements UiDocumentView.Extension {

    private static final Logger LOGGER = LoggerFactory.getLogger("ui-script");

    private final UiDocumentInstance ui;
    private final UiScriptOptions options;
    private final UiScriptConsole console;
    private final GraphDebugger debugger;

    /** Runs the modules' top level, where they declare converters: before the document is bound. */
    static UiScriptRuntime load(UiDocumentInstance ui, UiScriptOptions options, UiScriptServices services) {
        return new UiScriptRuntime(ui, options == null ? UiScriptOptions.DEFAULTS : options,
            services == null ? UiScriptServices.NONE : services);
    }

    private UiScriptRuntime(UiDocumentInstance ui, UiScriptOptions options, UiScriptServices services) {
        this.ui = ui;
        this.options = options;
        console = new UiScriptConsole(ui);
        debugger = options.graphDebug() ? new GraphDebugger(ui) : null;
        ui.answer("script", id -> {
            String source = ui.context().source().script(Wire.text(id));
            return source == null ? null : UiValue.of(source);
        });
        ui.answer("graphs", id -> graphs(Wire.text(id)));
        ui.answer("sound", v -> {
            services.playSound(Wire.text(Wire.item(v, 0)), object(Wire.item(v, 1)));
            return null;
        });
        ui.answer("navigate", v -> UiValue.of(services.navigate(Wire.text(Wire.item(v, 0)), object(Wire.item(v, 1)))));
        ui.answer("request_close", v -> {
            services.requestClose();
            return null;
        });
        ui.answer("script_log", v -> {
            log(Wire.text(Wire.item(v, 0)), Wire.text(Wire.item(v, 1)));
            return null;
        });
        ui.call("scripts_load", UiValue.of(options.memoryLimitBytes()), UiValue.of(options.deadlineMillis()),
            UiValue.of(options.instructionBudget()), UiValue.of(options.graphDebug()), UiValue.of(options.randomHashSeed()));
    }

    /** {@code on_open} of every module, once the document is bound. */
    void open() {
        ui.call("scripts_open");
    }

    private static UiValue.Obj object(UiValue v) {
        return v instanceof UiValue.Obj o ? o : UiValue.Obj.EMPTY;
    }

    private static void log(String level, String line) {
        switch (level) {
            case "ERROR" -> LOGGER.error(line);
            case "WARNING" -> LOGGER.warn(line);
            default -> LOGGER.info(line);
        }
    }

    // ── graphs: compiled here, run natively ─────────────────────────────────

    /** {@code [{id, lua, problems: [{severity, node, message}]}]}; no {@code lua} for a graph with errors. */
    private UiValue graphs(String documentId) {
        OmuiArchive doc = documentId.equals(ui.document().manifest().documentId()) ? ui.document()
            : ui.context().source().component(documentId);
        GraphEnvironment env = DocumentEnvironment.of(doc, ui.context().source());
        List<UiValue> out = new ArrayList<>();
        for (UiGraph graph : doc.graphs().values()) {
            List<UiValue> problems = new ArrayList<>();
            String lua = derived(documentId, graph, env, problems);
            if (lua == null) {
                CompiledGraph c = GraphCompiler.compile(graph, env, options.graphDebug());
                lua = c.lua();
                for (GraphDiagnostic d : c.diagnostics()) {
                    if (d.severity() != GraphDiagnostic.Severity.INFO) {
                        problems.add(problem(d.isError() ? "error" : "warning", d.location(), d.code() + ": " + d.message()));
                    }
                }
            }
            out.add(Wire.object("id", UiValue.of(graph.id()), "lua", lua == null ? null : UiValue.of(lua), "problems",
                new UiValue.Arr(problems)));
        }
        return new UiValue.Arr(out);
    }

    /**
     * The chunk an export carries, when it is still this graph's by this compiler; else null. The recorded hashes only
     * prove which graph a chunk claims to come from, so documents nobody vouches for always compile.
     */
    private String derived(String documentId, UiGraph graph, GraphEnvironment env, List<UiValue> problems) {
        if (options.graphDebug() || !options.trustDerivedGraphs()) {
            return null;
        }
        UiDocumentSource.DerivedLua d = ui.context().source().derivedGraph(documentId, graph.id());
        if (d == null) {
            return null;
        }
        boolean keys = GraphCompiler.COMPILER.equals(d.compiler()) && GraphCompiler.VERSION.equals(d.compilerVersion())
            && GraphCompiler.sourceSha256(graph).equals(d.sourceSha256());
        // The chunk also records the Lua signatures and signal contracts it was built against.
        if (keys && GraphInputs.sha256(graph, env).equals(GraphInputs.recorded(d.lua()))) {
            return d.lua();
        }
        problems.add(problem("info", "", "derived Lua of graph " + graph.id() + " was built by " + d.compiler() + " "
            + d.compilerVersion() + (keys ? " against other Lua signatures or signal contracts" : " for another source")
            + "; compiled it again"));
        return null;
    }

    private static UiValue problem(String severity, String node, String message) {
        return Wire.object("severity", UiValue.of(severity), "node", UiValue.of(node), "message", UiValue.of(message));
    }

    // ── a frame ─────────────────────────────────────────────────────────────

    /** Nothing to do: scripts run in the document's own frame. */
    @Override
    public void frame(double dt) {
    }

    /** Timers, what settled, and every {@code update}; {@code UiDocumentView.frame} does it. */
    public void update(double dt) {
        ui.call("scripts_update", UiValue.of(dt));
    }

    /** Starts and stops the scripts of component instances that came or went; {@code UiDocumentView.layout} does it. */
    public void settle() {
        ui.call("scripts_settle");
    }

    /** After the document reloaded: its new modules; one that does not compile keeps its last version. */
    public void reload() {
        ui.call("scripts_reload");
    }

    /** {@code on_close} of every module; what they hold ends. */
    @Override
    public void close() {
        ui.call("scripts_close");
    }

    // ── what it reports ─────────────────────────────────────────────────────

    private UiValue get(String field) {
        return Wire.get(ui.call("scripts"), field);
    }

    /** Whether the document has code-behind and a Lua state runs it. */
    public boolean isScripted() {
        return Wire.flag(get("scripted"));
    }

    public boolean isClosed() {
        return ui.isClosed() || Wire.flag(get("closed"));
    }

    /** The last 200. */
    public List<UiScriptDiagnostic> diagnostics() {
        return Wire.list(ui.call("script_diagnostics"), d -> new UiScriptDiagnostic(
            UiScriptDiagnostic.Severity.valueOf(Wire.text(Wire.item(d, 0))),
            UiScriptDiagnostic.Code.valueOf(Wire.text(Wire.item(d, 1))), Wire.text(Wire.item(d, 2)),
            Wire.whole(Wire.item(d, 3)), Wire.text(Wire.item(d, 4)), Wire.text(Wire.item(d, 5)),
            Wire.text(Wire.item(d, 6))));
    }

    public UiScriptConsole console() {
        return console;
    }

    /** Null unless graphs were compiled for debugging. */
    public GraphDebugger graphDebugger() {
        return debugger;
    }

    /** The Lua of running graphs by {@code id}, or {@code id@instance}. */
    public Map<String, String> graphChunks() {
        Map<String, String> out = new LinkedHashMap<>();
        Wire.fields(ui.call("graph_sources")).forEach((id, lua) -> out.put(id, Wire.text(lua)));
        return out;
    }

    /** What runs: {@code chunk}, or {@code chunk@instance}. */
    public List<String> modules() {
        return Wire.list(get("modules"), Wire::text);
    }

    /** Seconds since load. */
    public double time() {
        return Wire.number(get("time"));
    }

    public long memoryUsed() {
        return count("memory");
    }

    public long memoryPeak() {
        return count("memoryPeak");
    }

    /** Actions, timers and animations scripts still wait for. */
    public int pendingCount() {
        return (int) count("pending");
    }

    /** Calls into Lua, and the time they took. */
    public long calls() {
        return count("calls");
    }

    public long callNanos() {
        return count("callNanos");
    }

    public long lastUpdateNanos() {
        return count("lastUpdateNanos");
    }

    private long count(String field) {
        return (long) Wire.number(get(field));
    }
}
