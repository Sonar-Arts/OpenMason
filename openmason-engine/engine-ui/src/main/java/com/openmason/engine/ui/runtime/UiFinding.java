package com.openmason.engine.ui.runtime;

import com.openmason.engine.ui.data.UiValue;

import java.util.List;

/**
 * One finding from importing a document or checking it against its host.
 *
 * @param severity {@link Severity#ERROR} blocks the operation; the others are advisory
 * @param code     stable, what tests and tools match on: {@code UNKNOWN_DATA_SOURCE}
 * @param entry    archive entry it is about ({@code document.json}), or empty for the document as a whole
 * @param pointer  JSON pointer inside {@code entry}, or empty
 */
public record UiFinding(Severity severity, String code, String entry, String pointer, String message) {

    public enum Severity { ERROR, WARNING, INFO }

    public boolean isError() {
        return severity == Severity.ERROR;
    }

    static List<UiFinding> list(UiValue v) {
        return Wire.list(v, f -> new UiFinding(Severity.valueOf(Wire.text(Wire.item(f, 0))), Wire.text(Wire.item(f, 1)),
            Wire.text(Wire.item(f, 2)), Wire.text(Wire.item(f, 3)), Wire.text(Wire.item(f, 4))));
    }

    /** {@code what} with the first five errors. */
    static String summary(String what, List<UiFinding> findings) {
        StringBuilder sb = new StringBuilder(what);
        int shown = 0;
        for (UiFinding f : findings) {
            if (!f.isError()) {
                continue;
            }
            sb.append(shown == 0 ? ": " : "; ").append(f);
            if (++shown == 5) {
                sb.append("; ...");
                break;
            }
        }
        return sb.toString();
    }

    @Override
    public String toString() {
        String where = entry.isEmpty() ? "" : " " + entry + (pointer.isEmpty() ? "" : "#" + pointer);
        return severity + " " + code + where + ": " + message;
    }
}
