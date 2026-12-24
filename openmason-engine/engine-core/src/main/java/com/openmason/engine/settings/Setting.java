package com.openmason.engine.settings;

import java.util.List;
import java.util.concurrent.CopyOnWriteArrayList;
import java.util.function.Consumer;

/**
 * One setting of a {@link SettingsStore}. {@link #get} is a field read, cheap enough for every frame; everything may be
 * called from any thread.
 */
public final class Setting<T> {

    private final SettingsStore store;
    private final SettingSpec<T> spec;
    final int index;
    /** What the native store holds, so reading it costs no call. */
    private volatile T value;
    private final List<Consumer<? super T>> listeners = new CopyOnWriteArrayList<>();

    Setting(SettingsStore store, SettingSpec<T> spec, int index) {
        this.store = store;
        this.spec = spec;
        this.index = index;
        refresh();
    }

    public String name() {
        return spec.name();
    }

    public SettingSpec<T> spec() {
        return spec;
    }

    public T get() {
        return value;
    }

    /**
     * Takes {@code value} under the setting's rule: brought into its range, an unknown choice replaced by the default. A
     * number that is not finite is ignored (logged).
     *
     * @return whether the setting has a different value now; if so its listeners have been called
     */
    public boolean set(T value) {
        return store.set(this, value);
    }

    /** Back to the default. */
    public boolean reset() {
        return store.reset(this);
    }

    /**
     * Why {@code value} breaks the setting's rule, worded to follow its name ("must be between 30 and 260"), or null when
     * {@link #set} would take it as it is (or round it to the setting's step).
     */
    public String problem(T value) {
        return store.problem(this, value);
    }

    /** Calls {@code listener} with the new value after every change, on the thread that made it. */
    public void onChange(Consumer<? super T> listener) {
        listeners.add(listener);
    }

    @SuppressWarnings("unchecked") // the store reads the type the spec names
    void refresh() {
        value = (T) store.read(spec, index);
    }

    void changed() {
        T now = value;
        for (Consumer<? super T> listener : listeners) listener.accept(now);
    }
}
