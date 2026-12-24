package com.openmason.engine.assets;

/**
 * One reference to an asset ({@link AssetRegistry#acquire}). The value behind it is shared by everyone who holds the
 * same id, and replaced when its files change: ask {@link #get} each time instead of keeping the value, or listen with
 * {@link AssetRegistry#onReload}. {@link #close} gives the reference back; the last one unloads the asset.
 */
public final class Asset<T> implements AutoCloseable {

    private final AssetRegistry registry;
    private final AssetRegistry.Entry entry;
    private boolean closed;

    Asset(AssetRegistry registry, AssetRegistry.Entry entry) {
        this.registry = registry;
        this.entry = entry;
    }

    public String id() {
        return entry.id;
    }

    /** True when {@link #get} returns at once. */
    public boolean isReady() {
        return registry.isReady(entry);
    }

    /** The current value, or null while it has none (still loading, or failed). Never waits. */
    @SuppressWarnings("unchecked")
    public T getIfReady() {
        return registry.isReady(entry) ? (T) entry.value : null;
    }

    /**
     * The current value; waits for the first one, loading it on this thread if no other has begun to.
     *
     * @throws IllegalStateException when it failed to load, with the reason as its cause
     */
    @SuppressWarnings("unchecked")
    public T get() {
        return (T) registry.await(entry);
    }

    /** Why the last load failed, or null when it did not. A failed reload leaves {@link #get} at the old value. */
    public String error() {
        return registry.error(entry);
    }

    /** Loads it again, although nothing changed (or to try once more after a failure). Lands in an update. */
    public void reload() {
        registry.reload(entry);
    }

    @Override
    public synchronized void close() {
        if (!closed) {
            closed = true;
            registry.release(entry);
        }
    }
}
