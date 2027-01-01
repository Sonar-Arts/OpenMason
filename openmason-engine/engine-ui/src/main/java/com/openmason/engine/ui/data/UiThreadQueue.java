package com.openmason.engine.ui.data;

import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.util.Map;
import java.util.concurrent.ConcurrentHashMap;
import java.util.concurrent.atomic.AtomicLong;

/**
 * Work handed to the UI thread (#289): the host's {@link UiHost#drain} runs it once a frame, in one order with posted
 * data. The thread that drains is the UI thread. A task that keeps posting itself goes on next frame.
 */
public final class UiThreadQueue {

    private static final Logger LOGGER = LoggerFactory.getLogger(UiThreadQueue.class);

    private final UiHost host;
    private final Map<Long, Runnable> tasks = new ConcurrentHashMap<>();
    private final AtomicLong lastTask = new AtomicLong();
    private volatile Thread owner;

    UiThreadQueue(UiHost host) {
        this.host = host;
    }

    /** Any thread. */
    public void post(Runnable task) {
        long id = lastTask.incrementAndGet();
        tasks.put(id, task);
        host.postTask(id);
    }

    /** The UI thread, or {@code null} before the first drain. */
    public Thread owner() {
        return owner;
    }

    void drains() {
        Thread current = Thread.currentThread();
        if (owner != current) {
            owner = current;
        }
    }

    /** One that fails is logged and does not stop the rest. */
    void run(long id) {
        try {
            tasks.remove(id).run();
        } catch (RuntimeException e) {
            LOGGER.error("UI task failed", e);
        }
    }
}
