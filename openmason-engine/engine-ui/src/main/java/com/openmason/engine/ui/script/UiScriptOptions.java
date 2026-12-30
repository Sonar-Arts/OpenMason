package com.openmason.engine.ui.script;

/**
 * Hard limits of one screen's Lua state, in place of those of its document's budgets.
 *
 * @param memoryLimitBytes  Lua heap cap; allocations past it fail
 * @param deadlineMillis    watchdog of any single call into Lua
 * @param instructionBudget opt-in instruction count per call; 0 = none
 */
public record UiScriptOptions(long memoryLimitBytes, double deadlineMillis, long instructionBudget) {

    public UiScriptOptions {
        if (memoryLimitBytes < 0 || !(deadlineMillis > 0) || instructionBudget < 0) {
            throw new IllegalArgumentException("invalid script limits");
        }
    }
}
