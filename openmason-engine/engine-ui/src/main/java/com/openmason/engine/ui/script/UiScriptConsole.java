package com.openmason.engine.ui.script;

import com.openmason.engine.ui.runtime.UiDocumentInstance;
import com.openmason.engine.ui.runtime.Wire;

import java.util.List;
import java.util.Locale;

/** What the scripts of a document printed, with their errors and warnings; the last 500. */
public record UiScriptConsole(UiDocumentInstance ui) {

    public enum Level { INFO, WARN, ERROR }

    public record Entry(double time, Level level, String source, String message) {
        @Override
        public String toString() {
            return String.format(Locale.ROOT, "%8.3f %-5s %s: %s", time, level, source, message);
        }
    }

    public List<Entry> entries() {
        return Wire.list(ui.call("script_console"), e -> new Entry(Wire.number(Wire.item(e, 0)),
            switch (Wire.text(Wire.item(e, 1))) {
                case "ERROR" -> Level.ERROR;
                case "WARNING" -> Level.WARN;
                default -> Level.INFO;
            }, Wire.text(Wire.item(e, 2)), Wire.text(Wire.item(e, 3))));
    }

    /** Changes with the entries. */
    public int revision() {
        return Wire.whole(Wire.get(ui.call("scripts"), "consoleRevision"));
    }

    public void clear() {
        ui.call("clear_console");
    }
}
