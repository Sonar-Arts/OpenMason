package com.openmason.main.systems.scene;

import com.openmason.engine.format.omsc.OMSCFormat;
import com.openmason.engine.rendering.viewer.scene.ModelInstance;
import com.openmason.engine.rendering.viewer.scene.ModelSource;
import com.openmason.engine.rendering.viewer.scene.OmoModelLoader;
import org.joml.Vector3f;
import org.junit.jupiter.api.Test;
import org.junit.jupiter.api.io.TempDir;

import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.StandardCopyOption;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Map;
import java.util.regex.Matcher;
import java.util.regex.Pattern;
import java.util.stream.Collectors;
import java.util.zip.ZipFile;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertTrue;

/**
 * What the C++ editor's scene viewer (cenda/apps/editor, OpenMason #207) is held to: edits of a scene, one a line, and below each what the
 * scene, its selection and its history were afterwards; and the manifests of the files saved in between. ctest {@code editor_scenes}
 * replays them against {@code cenda/tests/fixtures/editor/scenes}, and this test holds those files to the Java classes. Recorded with
 * {@code -Dopenmason.scenes.record=true}, never from the C++ side. {@code geometry.txt} there (picks, drops, group drags) was recorded
 * from the Java scene viewer before it was removed.
 *
 * <p>Ids and times differ from run to run: the manifests have "#1", "#2" ... for the instances, in their order, and no times.
 */
class SceneStepsFixtureTest {

    private static final Path FILES = Path.of(System.getProperty("openmason.scenes.dir", "../openmason-engine/cenda/tests/fixtures/editor/scenes"));
    private static final boolean RECORD = Boolean.getBoolean("openmason.scenes.record");

    @TempDir
    Path project;

    private SceneSession session;
    private SceneService service;
    private SceneDocument document;
    private SceneSelectionState selection;
    private SceneActions actions;

    /** Loads what is an archive; drawing is not looked at here. */
    private static final class Source implements ModelSource {
        @Override
        public OmoModelLoader.Loaded load(Path path) throws IOException {
            return load(Files.readAllBytes(path), path.getFileName().toString());
        }

        @Override
        public OmoModelLoader.Loaded load(byte[] omo, String name) throws IOException {
            if (omo.length < 2 || omo[0] != 'P' || omo[1] != 'K') throw new IOException("no archive");
            return new OmoModelLoader.Loaded(null, name, new int[0]);
        }
    }

    @Test
    void theScenesAreWhatThisEditorMakes() throws Exception {
        session = new SceneSession(new Source(), handle -> { });
        service = session.getSceneService();
        document = session.getDocument();
        selection = session.getSelection();
        actions = session.getActions();

        List<String> told = new ArrayList<>();
        for (String line : Files.readAllLines(FILES.resolve("scenes.steps"))) {
            if (line.startsWith("  ")) continue; // what an earlier run told
            told.add(line);
            if (line.isBlank() || line.startsWith("#")) continue;
            step(line.split(" "));
            told.addAll(state());
        }
        String all = String.join("\n", told) + "\n";
        if (RECORD) Files.writeString(FILES.resolve("scenes.steps"), all);
        assertEquals(Files.readString(FILES.resolve("scenes.steps")), all);
    }

    private void step(String[] s) throws Exception {
        switch (s[0]) {
            case "file" -> Files.copy(FILES.resolve("../meshes").resolve(s[2]), made(project.resolve(s[1])), StandardCopyOption.REPLACE_EXISTING);
            case "junk" -> Files.writeString(made(project.resolve(s[1])), "junk");
            case "forget" -> Files.delete(project.resolve(s[1]));
            case "new" -> service.newScene("Untitled Scene");
            case "place" -> {
                SceneModelRef ref = service.addModelFromFile(project.resolve(s[1]), project);
                actions.place(ref, ref.sourceName().replaceFirst("(?i)\\.omo$", ""), f(s[2]), f(s[3]), f(s[4]));
            }
            case "select" -> click(s, selection::select);
            case "toggle" -> click(s, selection::toggle);
            case "range" -> click(s, id -> selection.selectRangeTo(id, document.instances()));
            case "all" -> {
                selection.clear();
                document.instances().forEach(i -> selection.toggle(i.id()));
            }
            case "nothing" -> actions.clearSelection();
            case "duplicate" -> actions.duplicateSelected();
            case "delete" -> actions.deleteSelected();
            case "rename" -> actions.rename(at(s[1]), String.join(" ", List.of(s).subList(2, s.length)));
            case "visible" -> actions.setVisible(at(s[1]), Boolean.parseBoolean(s[2]));
            case "locked" -> actions.setLocked(at(s[1]), Boolean.parseBoolean(s[2]));
            case "transform" -> actions.setTransform(at(s[1]), v(s, 2), v(s, 5), v(s, 8));
            case "undo" -> actions.undo();
            case "redo" -> actions.redo();
            case "camera" -> session.look().applyCameraState(new OMSCFormat.CameraState(s[1], f(s[2]), f(s[3]), f(s[4]), f(s[5]), f(s[6]), f(s[7]), f(s[8])));
            case "view" -> session.look().applyViewportState(new OMSCFormat.ViewportState(0, 0, b(s[1]), b(s[2]), b(s[3]), false, true, b(s[4]), f(s[5])));
            case "import" -> service.importMissingModelsToProject(project);
            case "open" -> service.openScene(project.resolve(s[1]).toString(), project);
            case "elsewhere" -> service.openScene(project.resolve(s[1]).toString(), null);
            case "save" -> {
                if (s.length > 1) service.saveSceneAs(made(project.resolve(s[1])).toString(), project);
                else assertTrue(service.saveScene(project));
                keep(Path.of(document.currentScenePath()));
            }
            case "keep" -> {
                assertTrue(service.saveIntoProject(project));
                keep(Path.of(document.currentScenePath()));
            }
            case "unlisted" -> without(project.resolve(s[1]), s[2]);
            default -> throw new IllegalArgumentException(s[0]);
        }
    }

    /** Takes the copies of a model out of a scene file, as a tool that cuts files short would. */
    private static void without(Path scene, String sourceName) throws IOException {
        Path cut = scene.resolveSibling("cut");
        try (ZipFile zip = new ZipFile(scene.toFile()); var out = new java.util.zip.ZipOutputStream(Files.newOutputStream(cut))) {
            String manifest = new String(zip.getInputStream(zip.getEntry("manifest.json")).readAllBytes(), StandardCharsets.UTF_8);
            Matcher m = Pattern.compile("\"sourceName\" : \"" + Pattern.quote(sourceName) + "\",\\s+\"file\" : \"([^\"]+)\"").matcher(manifest);
            assertTrue(m.find());
            for (var e : java.util.Collections.list(zip.entries())) {
                if (e.getName().equals(m.group(1))) continue;
                out.putNextEntry(new java.util.zip.ZipEntry(e.getName()));
                out.write(zip.getInputStream(e).readAllBytes());
                out.closeEntry();
            }
        }
        Files.move(cut, scene, StandardCopyOption.REPLACE_EXISTING);
    }

    private void keep(Path file) throws IOException {
        String text;
        try (ZipFile zip = new ZipFile(file.toFile())) {
            text = new String(zip.getInputStream(zip.getEntry("manifest.json")).readAllBytes(), StandardCharsets.UTF_8).replace("\r\n", "\n");
        }
        Map<String, String> ids = new HashMap<>();
        text = Pattern.compile("\"id\" : \"([^\"]+)\"").matcher(text).replaceAll(m -> "\"id\" : \"" + ids.computeIfAbsent(m.group(1), i -> "#" + (ids.size() + 1)) + "\"");
        text = text.replaceAll("\"(createdAt|lastSavedAt)\" : \"[^\"]+\"", "\"$1\" : \"\"");
        String name = file.getFileName().toString().replace(".omsc", "").replace(' ', '-').toLowerCase() + "-" + (saves.merge(file.toString(), 1, Integer::sum)) + ".json";
        if (RECORD) Files.writeString(FILES.resolve(name), text);
        assertEquals(Files.readString(FILES.resolve(name)), text, name);
    }

    private final Map<String, Integer> saves = new HashMap<>();

    private List<String> state() {
        List<String> out = new ArrayList<>();
        out.add("  " + document.sceneName() + "; undo: " + actions.undoDescription() + "; redo: " + actions.redoDescription());
        List<ModelInstance> all = document.instances();
        for (ModelInstance i : all) {
            var t = i.transform();
            SceneModelRef ref = document.modelFor(i);
            out.add("  " + (i.id().equals(selection.primary()) ? ">" : selection.isSelected(i.id()) ? "+" : "-") + (i.isVisible() ? " O" : " -") + (i.isLocked() ? " L " : " _ ")
                    + i.name() + " | " + ref.status() + " | " + java.util.stream.Stream.of(t.getPositionX(), t.getPositionY(), t.getPositionZ(), t.getRotationX(), t.getRotationY(),
                    t.getRotationZ(), t.getScaleX(), t.getScaleY(), t.getScaleZ()).map(String::valueOf).collect(Collectors.joining(" ")));
        }
        for (OMSCFormat.InstanceEntry o : document.orphanInstances()) out.add("  ? " + o.name());
        return out;
    }

    private void click(String[] s, java.util.function.Consumer<String> what) {
        what.accept(at(s[1]).id());
    }

    private ModelInstance at(String place) {
        return document.instances().get(Integer.parseInt(place));
    }

    private static Path made(Path file) throws IOException {
        Files.createDirectories(file.getParent());
        return file;
    }

    private static float f(String s) {
        return Float.parseFloat(s);
    }

    private static boolean b(String s) {
        return Boolean.parseBoolean(s);
    }

    private static Vector3f v(String[] s, int from) {
        return new Vector3f(f(s[from]), f(s[from + 1]), f(s[from + 2]));
    }
}
