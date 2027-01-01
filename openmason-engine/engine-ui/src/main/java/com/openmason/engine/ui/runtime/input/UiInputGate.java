package com.openmason.engine.ui.runtime.input;

import com.openmason.engine.ui.data.UiValue;
import com.openmason.engine.ui.runtime.UiDocumentInstance;
import com.openmason.engine.ui.runtime.Wire;

import java.util.List;
import java.util.Locale;
import java.util.Objects;
import java.util.Set;

/**
 * The input part of showing a screen (#288): which {@link InputCapability}s a document needs, components included, in a
 * locale, that a host lacks. A host refuses a screen while this returns anything; it is never shown with input quietly
 * missing. The needs are native ({@code ui/src/input_gate.cpp}, docs/ui-program/ui-input.md).
 */
public final class UiInputGate {

    /** One unmet need, with the first element (its key) that has it. */
    public record Block(InputCapability capability, String nodeId, String reason) {
    }

    private UiInputGate() {
    }

    /** Needs {@code host} does not meet; empty means the input gate is open. */
    public static List<Block> check(UiDocumentInstance ui, Locale locale, Set<InputCapability> host) {
        return ask(ui, locale, capabilities(host), false);
    }

    /** Re-checks a running screen, whose locale and elements may change. */
    public static Monitor monitor(UiDocumentInstance ui, Set<InputCapability> host) {
        return new Monitor(ui, host);
    }

    /** See {@link #monitor}. Single-threaded, like the instance. */
    public static final class Monitor {
        private final UiDocumentInstance ui;
        private final UiValue host;

        private Monitor(UiDocumentInstance ui, Set<InputCapability> host) {
            this.ui = Objects.requireNonNull(ui, "ui");
            this.host = capabilities(host);
        }

        /** What blocks the screen in {@code current}. Cheap to ask every frame: looks again only when something changed. */
        public List<Block> poll(Locale current) {
            return ask(ui, current, host, true);
        }
    }

    private static List<Block> ask(UiDocumentInstance ui, Locale locale, UiValue host, boolean poll) {
        return Wire.list(ui.call("input_gate", UiValue.of(locale.toLanguageTag()), host, UiValue.of(poll)), b ->
            new Block(InputCapability.valueOf(Wire.text(Wire.item(b, 0))), Wire.text(Wire.item(b, 1)),
                Wire.text(Wire.item(b, 2))));
    }

    private static UiValue capabilities(Set<InputCapability> host) {
        return Wire.texts(host.stream().map(Enum::name).toList());
    }
}
