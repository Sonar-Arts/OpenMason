package com.openmason.main.systems.uiPreview;

import com.openmason.engine.ui.paint.MasonPaint;
import com.openmason.engine.ui.runtime.NativeUi;
import com.openmason.engine.ui.script.UiScriptChecker;
import org.junit.jupiter.api.Tag;
import org.junit.jupiter.api.Test;

import java.util.List;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assumptions.assumeTrue;

/**
 * #283: the engine's native UI runtime loads and compiles Lua from the tool module (its own
 * test JVM, module path and working directory), not just inside the engine.
 */
@Tag("regression")
class LuaHostToolSmokeTest {

    @Test
    void codeBehindRunsThroughTheEngineLuaHost() {
        assumeTrue(MasonPaint.isAvailable(), "the native UI library is not built");
        NativeUi.require();
        assertEquals(List.of(), UiScriptChecker.check("local slots = {'resume', 'quit'} return #slots", "main.lua"));
        assertEquals("main.lua:1", UiScriptChecker.check("local x = = 1", "main.lua").getFirst().location());
    }
}
