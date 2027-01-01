package com.openmason.engine.ui.data;

import java.util.ArrayDeque;

/**
 * The native UI calls on this thread's stack, over every host and document: a change of data enters the documents that
 * watch it, their handlers come back to Java, and so on. What may not happen below native code waits here for the
 * outermost call to return: freeing a document one of whose own frames is on the stack, and the errors of handlers.
 *
 * <p>Around every call that may come back: {@code enter(); try { ... } finally { leave(); }}.
 */
public final class NativeCalls {

    private static final ThreadLocal<NativeCalls> HERE = ThreadLocal.withInitial(NativeCalls::new);

    private final ArrayDeque<Runnable> waiting = new ArrayDeque<>();
    private int depth;
    private Error thrown;

    private NativeCalls() {
    }

    public static void enter() {
        HERE.get().depth++;
    }

    /** Of the outermost call: runs what waited, then throws what a handler threw. */
    public static void leave() {
        NativeCalls here = HERE.get();
        if (--here.depth > 0) {
            return;
        }
        for (Runnable r = here.waiting.poll(); r != null; r = here.waiting.poll()) {
            r.run();
        }
        Error e = here.thrown;
        if (e != null) {
            here.thrown = null;
            throw e;
        }
    }

    /** Now, or when the outermost native call has returned. */
    public static void whenOut(Runnable task) {
        NativeCalls here = HERE.get();
        if (here.depth == 0) {
            task.run();
        } else {
            here.waiting.add(task);
        }
    }

    /** For an upcall that caught it: nothing may be thrown through native code. The first one counts. */
    public static void failed(Error e) {
        NativeCalls here = HERE.get();
        if (here.thrown == null) {
            here.thrown = e;
        }
    }
}
