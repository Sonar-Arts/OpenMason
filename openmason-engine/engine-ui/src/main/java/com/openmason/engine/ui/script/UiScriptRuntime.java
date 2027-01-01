package com.openmason.engine.ui.script;

import com.openmason.engine.ui.data.UiValue;
import com.openmason.engine.ui.runtime.UiDocumentInstance;
import com.openmason.engine.ui.runtime.Wire;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

/**
 * The code-behind and behaviour graphs of one open document (docs/ui-program/ui-scripting.md). Lua and its {@code ui}
 * API are native; what scripts ask their host for beyond its data is answered here ({@link UiScriptServices}).
 */
public final class UiScriptRuntime {

    private static final Logger LOGGER = LoggerFactory.getLogger("ui-script");

    private final UiDocumentInstance ui;

    private UiScriptRuntime(UiDocumentInstance ui) {
        this.ui = ui;
    }

    /**
     * Runs the modules, which declares their converters; {@link #open} comes after the bindings.
     *
     * @param limits null: those of the document's budgets
     */
    public static UiScriptRuntime load(UiDocumentInstance ui, UiScriptOptions limits, UiScriptServices services) {
        UiScriptServices to = services == null ? UiScriptServices.NONE : services;
        ui.answer("sound", v -> {
            to.playSound(Wire.text(Wire.item(v, 0)), object(Wire.item(v, 1)));
            return null;
        });
        ui.answer("navigate", v -> to.navigate(Wire.text(Wire.item(v, 0)), object(Wire.item(v, 1))));
        ui.answer("request_close", v -> {
            to.requestClose();
            return null;
        });
        ui.answer("script_log", v -> {
            log(Wire.text(Wire.item(v, 0)), Wire.text(Wire.item(v, 1)));
            return null;
        });
        if (limits == null) {
            ui.call("scripts_load");
        } else {
            ui.call("scripts_load", UiValue.of(limits.memoryLimitBytes()), UiValue.of(limits.deadlineMillis()),
                UiValue.of(limits.instructionBudget()), UiValue.FALSE, UiValue.TRUE);
        }
        return new UiScriptRuntime(ui);
    }

    /** The modules see the document and its host; {@code on_open} runs. */
    public void open() {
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

    public void close() {
        ui.call("scripts_close");
    }

    /** Whether the document has code-behind or graphs at all. */
    public boolean isScripted() {
        return Wire.flag(get("scripted"));
    }

    public List<UiScriptDiagnostic> diagnostics() {
        return Wire.list(ui.call("script_diagnostics"), d -> new UiScriptDiagnostic(
            UiScriptDiagnostic.Severity.valueOf(Wire.text(Wire.item(d, 0))),
            UiScriptDiagnostic.Code.valueOf(Wire.text(Wire.item(d, 1))), Wire.text(Wire.item(d, 2)),
            Wire.whole(Wire.item(d, 3)), Wire.text(Wire.item(d, 4)), Wire.text(Wire.item(d, 5)),
            Wire.text(Wire.item(d, 6))));
    }

    /** What runs: {@code chunk}, or {@code chunk@instance} of a component. */
    public List<String> modules() {
        return Wire.list(get("modules"), Wire::text);
    }

    /** The Lua of the running graphs by {@code id} or {@code id@instance}. */
    public Map<String, String> graphChunks() {
        Map<String, String> out = new LinkedHashMap<>();
        Wire.fields(ui.call("graph_sources")).forEach((id, lua) -> out.put(id, Wire.text(lua)));
        return out;
    }

    private UiValue get(String field) {
        return Wire.get(ui.call("scripts"), field);
    }
}
