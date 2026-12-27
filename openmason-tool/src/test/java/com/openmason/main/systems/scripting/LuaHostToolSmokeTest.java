package com.openmason.main.systems.scripting;

import com.openmason.engine.ui.paint.MasonPaint;
import com.openmason.engine.ui.runtime.NativeUi;
import org.junit.jupiter.api.Tag;
import org.junit.jupiter.api.Test;

import static org.junit.jupiter.api.Assertions.assertNull;
import static org.junit.jupiter.api.Assertions.assertTrue;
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
        assertNull(NativeUi.scriptError("local slots = {'resume', 'quit'} return #slots", "main.lua"));
        String error = NativeUi.scriptError("local x = = 1", "main.lua");
        assertTrue(error.startsWith("main.lua:1:"), error);
    }
}
