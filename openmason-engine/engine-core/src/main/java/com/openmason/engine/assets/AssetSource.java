package com.openmason.engine.assets;

import java.io.IOException;
import java.io.InputStream;
import java.net.JarURLConnection;
import java.net.URISyntaxException;
import java.net.URL;
import java.nio.file.FileSystem;
import java.nio.file.FileSystems;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.List;
import java.util.Map;
import java.util.TreeSet;
import java.util.stream.Stream;

/**
 * Where an {@link AssetRegistry} reads files, supplied by the module that owns them: under JPMS the engine cannot see
 * another module's resources. Paths are absolute resource paths ({@code /sbe/Mobs/SB_Cow.sbe}).
 */
public interface AssetSource {

    /** Opens {@code path}, or returns null when there is no such file. */
    InputStream open(String path) throws IOException;

    /** The paths of the files directly in {@code folder} whose names end with {@code suffix} (any case), sorted. */
    List<String> list(String folder, String suffix) throws IOException;

    /** One lookup in the owning module; write it as a lambda, so that the module asking is the owner. */
    @FunctionalInterface
    interface Opener {
        InputStream open(String path) throws IOException;
    }

    /** Finds a resource folder of the owning module: {@code name -> Mine.class.getClassLoader().getResource(name)}. */
    @FunctionalInterface
    interface Folders {
        URL find(String name);
    }

    /** The resources of a module, from its class folder or its jar. */
    static AssetSource resources(Opener opener, Folders folders) {
        return new AssetSource() {
            @Override
            public InputStream open(String path) throws IOException {
                return opener.open(path);
            }

            @Override
            public List<String> list(String folder, String suffix) throws IOException {
                URL url = folders.find(relative(folder));
                if (url == null) return List.of();
                if (url.openConnection() instanceof JarURLConnection jar) {
                    // A view of its own, not the system-wide one per jar: another thread may be listing it too.
                    try (FileSystem files = FileSystems.newFileSystem(path(jar.getJarFileURL()), Map.of())) {
                        return listDirectory(files.getPath(relative(folder)), folder, suffix);
                    }
                }
                return listDirectory(path(url), folder, suffix);
            }
        };
    }

    /**
     * {@code directory} first, then {@code fallback}: a development build reading the source tree its resources were
     * copied from, so an edited file counts without a rebuild. A folder that exists in {@code directory} is listed
     * from there alone, so a file deleted from the source tree is gone although its copy is not.
     */
    static AssetSource overlay(Path directory, AssetSource fallback) {
        return new AssetSource() {
            @Override
            public InputStream open(String path) throws IOException {
                Path file = directory.resolve(relative(path));
                return Files.isRegularFile(file) ? Files.newInputStream(file) : fallback.open(path);
            }

            @Override
            public List<String> list(String folder, String suffix) throws IOException {
                Path dir = directory.resolve(relative(folder));
                return Files.isDirectory(dir) ? listDirectory(dir, folder, suffix) : fallback.list(folder, suffix);
            }
        };
    }

    private static Path path(URL url) throws IOException {
        try {
            return Path.of(url.toURI());
        } catch (URISyntaxException e) {
            throw new IOException("resource location " + url, e);
        }
    }

    private static String relative(String path) {
        int start = 0, end = path.length();
        while (start < end && path.charAt(start) == '/') start++;
        while (end > start && path.charAt(end - 1) == '/') end--;
        return path.substring(start, end);
    }

    private static List<String> listDirectory(Path dir, String folder, String suffix) throws IOException {
        if (!Files.isDirectory(dir)) return List.of();
        TreeSet<String> out = new TreeSet<>();
        try (Stream<Path> files = Files.list(dir)) {
            files.map(p -> p.getFileName().toString())
                .filter(n -> n.regionMatches(true, n.length() - suffix.length(), suffix, 0, suffix.length()))
                .forEach(n -> out.add("/" + relative(folder) + "/" + n));
        }
        return List.copyOf(out);
    }
}
