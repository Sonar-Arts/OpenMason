package com.openmason.engine.ui.assets;

import com.openmason.engine.format.omt.OMTArchive;
import com.openmason.engine.format.omt.TextureBytes;
import com.openmason.engine.format.omui.UiBytes;
import com.openmason.engine.format.omui.UiDependency.Kind;
import com.openmason.engine.format.omui.UiFormatException;
import com.openmason.engine.format.omui.io.NativeAuthor;
import com.openmason.engine.format.omui.io.WireList;
import com.openmason.engine.format.spi.Formats;

import java.io.IOException;
import java.lang.reflect.Type;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

/**
 * A host's {@link AssetSource}s for native code, which asks for what they hold and for the size of a game's own texture
 * containers. Used by the asset operations; not for hosts.
 */
public final class NativeSources implements NativeAuthor.Host {

    private final List<? extends AssetSource> sources;
    private final boolean bytesCross;
    private final Map<String, UiBytes> found = new HashMap<>(); // by hash

    private NativeSources(List<? extends AssetSource> sources, boolean bytesCross) {
        this.sources = List.copyOf(sources);
        this.bytesCross = bytesCross;
    }

    public static NativeSources of(List<? extends AssetSource> sources) {
        return new NativeSources(sources, true);
    }

    /** For operations that only compare hashes: what is found stays here. */
    static NativeSources hashes(List<? extends AssetSource> sources) {
        return new NativeSources(sources, false);
    }

    private record Source(String name, AssetOrigin origin, String packId) {
    }

    /** The sources as an operation's argument. */
    public Object wire() {
        return sources.stream().map(s -> new Source(s.name(), s.origin(), s.packId())).toList();
    }

    /** Runs an operation that asks for them; {@code args} have to name them ({@link #wire}). */
    public <T> T call(Type type, String operation, Object... args) throws UiFormatException {
        return NativeAuthor.call(type, this, operation, args);
    }

    /** The same for one that refuses nothing. */
    public <T> T ask(Type type, String operation, Object... args) {
        try {
            return call(type, operation, args);
        } catch (UiFormatException e) {
            throw new IllegalStateException(e);
        }
    }

    /** The bytes of an asset that was found, or null. */
    public UiBytes bytes(String sha256) {
        return found.get(sha256);
    }

    /** The project as an operation's argument: native code reads its files itself. */
    public static Object project(ProjectAssetSource project) {
        return Map.of("root", project.folder().root().toString(), "folder", project.conventionDir(), "containers",
                containers());
    }

    public static List<String> containers() {
        return Formats.textureContainerExtensions();
    }

    @WireList
    private record Find(int source, String id, Kind kind, String hint) {
    }

    private record Answer(String location, String sha256, UiBytes bytes, String failed) {
    }

    @Override
    public Object answer(String question, NativeAuthor.Encoded about) {
        if (question.equals("texture_size")) {
            OMTArchive omt = TextureBytes.archive(about.<UiBytes>as(UiBytes.class).toArray());
            return omt == null ? null : List.of(omt.canvasSize().width(), omt.canvasSize().height());
        }
        Find f = about.as(Find.class);
        try {
            ResolvedAsset a = sources.get(f.source()).find(f.id(), f.kind(), f.hint());
            if (a == null) {
                return null;
            }
            found.put(a.sha256(), a.bytes());
            return new Answer(a.location(), a.sha256(), bytesCross ? a.bytes() : null, null);
        } catch (IOException e) {
            return new Answer(null, null, null, String.valueOf(e.getMessage()));
        }
    }
}
