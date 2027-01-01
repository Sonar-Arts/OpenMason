package com.openmason.engine.assets;

import java.io.FileNotFoundException;
import java.io.IOException;
import java.io.InputStream;
import java.util.List;

/**
 * One load of one asset, as its {@link AssetType.Loader} sees it. Everything read through it is remembered: when one of
 * those files changes, a listed folder gains or loses a file, or an asset required here is reloaded, this asset is
 * loaded again. Only valid during the load, on its thread.
 */
public final class AssetLoad {

    private final AssetRegistry registry;
    final AssetRegistry.Entry entry;

    AssetLoad(AssetRegistry registry, AssetRegistry.Entry entry) {
        this.registry = registry;
        this.entry = entry;
    }

    /** The id of the asset being loaded. */
    public String id() {
        return entry.id;
    }

    /** Opens a file of the registry's source, or returns null when there is none (it counts when it appears). */
    public InputStream open(String path) throws IOException {
        dependOnFile(path);
        return registry.source().open(path);
    }

    /** Reads a file. @throws FileNotFoundException when there is none */
    public byte[] read(String path) throws IOException {
        try (InputStream in = open(path)) {
            if (in == null) throw new FileNotFoundException("no file " + path);
            return in.readAllBytes();
        }
    }

    /** The files directly in {@code folder} whose names end with {@code suffix}, sorted. */
    public List<String> list(String folder, String suffix) throws IOException {
        registry.dependOnListing(entry, folder, suffix);
        return registry.source().list(folder, suffix);
    }

    /** This asset is made from {@code path} although it is not read through here. */
    public void dependOnFile(String path) {
        registry.dependOnFile(entry, path);
    }

    /** Begins loading assets that will be {@linkplain #require required}, on the registry's workers. */
    public void prepare(AssetType<?> type, List<String> ids) {
        for (String id : ids) registry.depend(entry, type, id);
    }

    /**
     * The value of another asset, which stays loaded as long as this one uses it. Waits for it. In a reload it is the
     * value that will land together with this one. The value of a type with a finish step is not finished yet: use
     * what needs that in this type's own finish step.
     *
     * @throws AssetException when it has no value, or the two would depend on each other
     */
    public <D> D require(AssetType<D> type, String id) throws AssetException {
        return registry.require(entry, type, id);
    }

    /**
     * The same for an asset of the registry's {@linkplain AssetRegistry.OtherHost other host}, which turns the answer into a value.
     *
     * @param type the number of its type
     */
    public AssetRegistry.Required require(int type, String id) throws AssetException {
        return registry.require(entry, type, id);
    }
}
