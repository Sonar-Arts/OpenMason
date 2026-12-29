package com.openmason.main.systems.uiEditor;

import com.openmason.main.systems.uiEditor.document.UiEditorDocument;
import com.openmason.main.systems.uiEditor.service.UiProjectContext;

import java.io.IOException;
import java.io.UncheckedIOException;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.List;
import java.util.Map;
import java.util.TreeMap;
import java.util.stream.Stream;

import static com.openmason.main.systems.uiEditor.UiDocFixtures.digest;

/** Edits of documents that belong to a project: the answer also has what changed in its folder, "+file:digest" and "-file". */
class UiDocProjectSteps extends UiDocSteps {

    protected final Path folder;
    protected final UiProjectContext project;
    private boolean open = true;
    private Map<String, String> files = Map.of();

    UiDocProjectSteps(Path temp) {
        try {
            folder = Files.createTempDirectory(temp, "project").toRealPath();
        } catch (IOException e) {
            throw new UncheckedIOException(e);
        }
        project = new UiProjectContext(() -> open ? folder : null);
    }

    @Override
    protected void show(String name, UiEditorDocument next) {
        next.setProject(project.folder());
        super.show(name, next);
    }

    @Override
    protected String state() throws Exception {
        StringBuilder out = new StringBuilder(super.state());
        Map<String, String> now = filesIn(folder);
        now.forEach((file, digest) -> {
            if (!digest.equals(files.get(file))) out.append(" +").append(file).append(':').append(digest);
        });
        files.keySet().stream().filter(f -> !now.containsKey(f)).forEach(f -> out.append(" -").append(f));
        files = now;
        return out.toString();
    }

    private static Map<String, String> filesIn(Path folder) throws IOException {
        Map<String, String> out = new TreeMap<>();
        try (Stream<Path> all = Files.walk(folder)) {
            for (Path f : all.filter(Files::isRegularFile).toList()) out.put(folder.relativize(f).toString().replace('\\', '/'), digest(Files.readAllBytes(f)));
        }
        return out;
    }

    @Override
    protected String step(List<String> s) throws Exception {
        switch (s.get(0)) {
            case "fetch" -> put(s.get(2), Files.readAllBytes(file(s.get(1))));
            case "write" -> put(s.get(1), UiDocFixtures.utf8(s.get(2)));
            case "gone" -> Files.delete(folder.resolve(s.get(1)));
            case "noproject" -> open = false;
            case "project" -> open = true;
            default -> { return super.step(s); }
        }
        project.entries(true);
        return null;
    }

    private void put(String relative, byte[] bytes) throws IOException {
        Path f = folder.resolve(relative);
        Files.createDirectories(f.getParent());
        Files.write(f, bytes);
    }

    /** Without where the project happens to be. */
    protected String tidy(String text) {
        return text.replace(folder.toString(), "<project>").replace('\\', '/');
    }
}
