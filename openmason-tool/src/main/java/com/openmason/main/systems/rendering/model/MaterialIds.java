package com.openmason.main.systems.rendering.model;

import java.util.concurrent.atomic.AtomicInteger;

/** The ids new materials get. They start at 1, since 0 is the default material. */
public final class MaterialIds {

    private static final AtomicInteger next = new AtomicInteger(1);

    private MaterialIds() {
    }

    public static int allocate() {
        return next.getAndIncrement();
    }

    /** After loading a file: new materials do not take the ids of those in it, up to {@code highest}. */
    public static void skipLoaded(int highest) {
        next.updateAndGet(current -> Math.max(current, highest + 1));
    }
}
