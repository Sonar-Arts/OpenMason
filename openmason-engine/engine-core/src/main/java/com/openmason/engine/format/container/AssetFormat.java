package com.openmason.engine.format.container;

import com.openmason.engine.abi.ContainerAbi;
import com.openmason.engine.cenda.NativeApi;

import java.io.IOException;
import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;

/**
 * One kind of file a game keeps its objects, textures or entities in, as the game describes it: the same JSON its Open Mason
 * plugin has under {@code assetContainers} ({@code openmason-engine/docs/plugins.md}, "Asset containers"). What only the editor
 * needs may be left out. Immutable, usable from any thread.
 */
public final class AssetFormat {

    private final MemorySegment handle;

    private AssetFormat(MemorySegment handle) {
        this.handle = handle;
    }

    /** @throws IllegalArgumentException what the description gets wrong, and where */
    public static AssetFormat of(String description) {
        ContainerAbi.API.require();
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment made = ContainerAbi.mct_format_read(arena.allocateFrom(description));
            if (made.equals(MemorySegment.NULL)) throw new IllegalArgumentException(error());
            return new AssetFormat(made.reinterpret(Arena.ofAuto(), ContainerAbi::mct_format_destroy));
        }
    }

    /**
     * Reads one.
     *
     * @param name   what messages call it
     * @param strict everything its manifest names must be there and have the checksum it says; else a wrong checksum is one of the
     *               {@link AssetFile#notes}
     * @throws IOException what is wrong with it
     */
    public AssetFile read(byte[] file, String name, boolean strict) throws IOException {
        if (file.length == 0) throw new IOException(name + ": the file is empty");
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment bytes = arena.allocateFrom(ValueLayout.JAVA_BYTE, file);
            MemorySegment open = ContainerAbi.mct_open(handle, bytes, file.length, arena.allocateFrom(name), strict ? ContainerAbi.MCT_STRICT : 0);
            if (open.equals(MemorySegment.NULL)) throw new IOException(name + ": " + error());
            return new AssetFile(open);
        }
    }

    private static String error() {
        return NativeApi.text(ContainerAbi.mct_last_error());
    }
}
