package com.openmason.engine.assets;

import java.util.function.Consumer;

/**
 * A kind of asset an {@link AssetRegistry} loads ({@link AssetRegistry#type}): how its value is made from files, and
 * what happens to a value nobody uses any more.
 */
public final class AssetType<T> {

    /** Decodes one asset, on any thread. What it reads through {@code load} is what makes it reload. */
    @FunctionalInterface
    public interface Loader<T> {
        /** @return the value, never null */
        T load(AssetLoad load) throws Exception;
    }

    /** The second step of loading on the owner thread (a GL upload), once every dependency is ready. */
    @FunctionalInterface
    public interface Finisher<T> {
        void finish(String id, T value) throws Exception;
    }

    final AssetRegistry registry;
    final int number;
    final String name;
    final Loader<T> loader;
    final Finisher<T> finisher;
    final Consumer<T> disposer;

    AssetType(AssetRegistry registry, int number, String name, Loader<T> loader, Finisher<T> finisher,
              Consumer<T> disposer) {
        this.registry = registry;
        this.number = number;
        this.name = name;
        this.loader = loader;
        this.finisher = finisher;
        this.disposer = disposer;
    }

    public String name() {
        return name;
    }

    /** What the native registry, and so another host of it, knows this type by. */
    public int number() {
        return number;
    }

    @Override
    public String toString() {
        return name;
    }
}
