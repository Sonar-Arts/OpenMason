package com.openmason.engine.ui.data;

import java.util.ArrayList;
import java.util.List;

/**
 * Whether the UI still wants the result of a running action (#289). A {@code cancellable} handler polls
 * {@link #isCancelled()} or registers {@link #onCancel} hooks; any other is never told, runs to completion, and its result
 * is dropped.
 */
public final class ActionContext {

    private final List<Runnable> cancelHooks = new ArrayList<>();
    private volatile boolean cancelled;

    ActionContext() {
    }

    public boolean isCancelled() {
        return cancelled;
    }

    /** Runs {@code hook} on the UI thread if the call is cancelled (immediately if it already was). */
    public void onCancel(Runnable hook) {
        if (cancelled) {
            hook.run();
        } else {
            cancelHooks.add(hook);
        }
    }

    /** @return what the hooks that threw say; never throws itself */
    List<String> cancel() {
        cancelled = true;
        List<String> failures = new ArrayList<>();
        for (Runnable r : cancelHooks) {
            try {
                r.run();
            } catch (RuntimeException e) {
                failures.add(e.toString());
            }
        }
        cancelHooks.clear();
        return failures;
    }
}
