package com.openmason.engine.ui.runtime;

import java.io.IOException;
import java.io.InputStream;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.Objects;

/**
 * Where a game keeps what its documents share: components, sheets, pictures, fonts and scripts by id, laid out as
 * {@code <folder><namespace>/<path><extension>} ({@code stonebreak:ui/textures/panel} is
 * {@code ui/content/UI/stonebreak/ui/textures/panel.sbt}).
 *
 * @param folder     ends with {@code /}
 * @param containers the game's own texture files, looked for before a plain {@code .omt}
 * @param opener     the resources, read by the module that owns them
 */
public record UiContent(String folder, List<TextureContainer> containers, Opener opener) {

    /** A ZIP with an {@code .omt} in it: {@code (".sbt", "texture.omt", "manifest.json")}. */
    public record TextureContainer(String extension, String texture, String manifest) {
    }

    @FunctionalInterface
    public interface Opener {
        /** @return null when there is no such file */
        InputStream open(String path) throws IOException;
    }

    /** For documents that share nothing. */
    public static final UiContent EMPTY = new UiContent("", List.of(), path -> null);

    public UiContent {
        Objects.requireNonNull(folder, "folder");
        containers = List.copyOf(containers);
        Objects.requireNonNull(opener, "opener");
        if (!folder.isEmpty() && !folder.endsWith("/")) {
            throw new IllegalArgumentException("folder must end with '/': " + folder);
        }
    }

    Map<String, Object> wire() {
        return Map.of("folder", folder, "containers", containers.stream().map(c -> Map.of("extension", c.extension(),
            "texture", c.texture(), "manifest", c.manifest())).toList());
    }

    /** What native code hears of {@code path}: its bytes, null for none, or why it cannot be read. */
    static Object read(Opener opener, String path) {
        try (InputStream in = opener.open(path)) {
            return in == null ? null : in.readAllBytes();
        } catch (IOException e) {
            Map<String, Object> failed = new LinkedHashMap<>();
            failed.put("failed", String.valueOf(e.getMessage()));
            return failed;
        }
    }
}
