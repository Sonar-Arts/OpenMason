package com.openmason.engine.ui.script;

import com.openmason.engine.ui.runtime.NativeUi;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.util.List;

/** Whether the native UI runtime (layout, scripts, painting) is there and of this build. Hosts check it at start. */
public final class UiNativeHealth {

    private static final Logger LOGGER = LoggerFactory.getLogger(UiNativeHealth.class);

    public record Status(List<String> problems) {
        public boolean ok() {
            return problems.isEmpty();
        }
    }

    private UiNativeHealth() {
    }

    public static Status check() {
        try {
            NativeUi.require();
        } catch (RuntimeException | LinkageError e) {
            LOGGER.error("[ui-native] {}", e.getMessage());
            return new Status(List.of(e.getMessage()));
        }
        return new Status(List.of());
    }
}
