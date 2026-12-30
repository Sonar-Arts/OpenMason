package com.openmason.engine.ui.script;

import com.openmason.engine.format.omui.io.NativeAuthor;
import com.openmason.engine.format.omui.io.WireTypes;

import java.util.List;

/**
 * The editor's static check of a code-behind module (#292), without running it: Lua syntax, {@code ui.x} members the
 * API does not have (with a suggestion), event names that are not UI events, and lifecycle hooks with near-miss names
 * ({@code onOpen} for {@code on_open}).
 * LuaLS gives the same API diagnostics in external editors, with the stubs the editor writes.
 */
public final class UiScriptChecker {

    private UiScriptChecker() {
    }

    public static List<UiScriptDiagnostic> check(String source, String chunk) {
        return NativeAuthor.ask(WireTypes.list(UiScriptDiagnostic.class), "script_check", source, chunk);
    }
}
