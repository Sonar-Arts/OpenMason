package com.openmason.main.systems.uiEditor;

import com.fasterxml.jackson.databind.JsonNode;
import com.fasterxml.jackson.databind.ObjectMapper;
import com.openmason.engine.format.omui.OmuiArchive;
import com.openmason.engine.format.omui.OmuiWriter;
import com.openmason.engine.format.omui.UiBytes;
import com.openmason.engine.format.omui.UiFormatException;
import com.openmason.engine.format.omui.UiValue;
import com.openmason.engine.format.omui.io.CanonicalJson;
import com.openmason.engine.format.omui.io.WireCodec;
import com.openmason.engine.ui.paint.MasonPaint;
import com.openmason.main.systems.uiEditor.ops.UiJson;

import java.io.IOException;
import java.lang.foreign.Arena;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.security.MessageDigest;
import java.security.NoSuchAlgorithmException;
import java.util.ArrayList;
import java.util.HexFormat;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.TreeMap;
import java.util.stream.Stream;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertFalse;
import static org.junit.jupiter.api.Assumptions.assumeTrue;

/**
 * The files the C++ editor's UI workspace (OpenMason #210) is held to, {@code cenda/tests/fixtures/editor/uidoc}: a line that asks or
 * edits, and below it, after "= ", what the Java classes answer. The {@code UiDoc*FixtureTest}s hold the files to these classes and the ctests
 * {@code editor_uidoc_replay*} hold the C++ ones to the files. Record the answers with {@code -Dopenmason.uidoc.record=true}, never from the C++
 * side: the questions stay as they are in the files.
 */
final class UiDocFixtures {

    static final Path FILES = Path.of(System.getProperty("openmason.uidoc.dir", "../openmason-engine/cenda/tests/fixtures/editor/uidoc"));
    static final boolean RECORD = Boolean.getBoolean("openmason.uidoc.record");
    static final ObjectMapper JSON = new ObjectMapper();
    /** Only for looking into a difference: the documents behind the digests, as JSON, by digest. */
    private static final String DUMP = System.getProperty("openmason.uidoc.dump");

    private UiDocFixtures() {
    }

    @FunctionalInterface
    interface Answer {
        String to(String line) throws Exception;
    }

    /** The files with this ending, each asked of a new {@link Answer}. */
    static void answerAll(String ending, java.util.function.Supplier<Answer> answers) throws Exception {
        assumeTrue(MasonPaint.isAvailable(), "the native UI library is unavailable");
        List<Path> scripts;
        try (Stream<Path> files = Files.list(FILES)) {
            scripts = files.filter(f -> f.toString().endsWith(ending)).sorted().toList();
        }
        assertFalse(scripts.isEmpty(), ending);
        for (Path script : scripts) {
            answer(script, answers.get());
        }
    }

    private static void answer(Path file, Answer answer) throws Exception {
        List<String> told = new ArrayList<>(), lines = Files.readAllLines(file);
        for (int i = 0; i < lines.size(); i++) {
            String line = lines.get(i);
            if (line.startsWith("= ")) continue; // what an earlier run told
            told.add(line);
            if (line.isBlank() || line.startsWith("#")) continue;
            String where = file.getFileName() + ":" + (i + 1) + ": " + line, now;
            try {
                now = "= " + answer.to(line).replace("\n", "\\n");
            } catch (Exception | AssertionError e) {
                throw new AssertionError(where, e);
            }
            if (!RECORD) assertEquals(i + 1 < lines.size() ? lines.get(i + 1) : "", now, where);
            told.add(now);
        }
        if (RECORD) Files.writeString(file, String.join("\n", told) + "\n");
    }

    // ── Words ────────────────────────────────────────────────────────────

    /** Parts between blanks; "..." is a JSON text, and blanks inside of that or of brackets do not count. */
    static List<String> words(String line) throws IOException {
        List<String> out = new ArrayList<>();
        StringBuilder word = new StringBuilder();
        boolean quoted = false;
        int depth = 0;
        for (int i = 0; i <= line.length(); i++) {
            char c = i < line.length() ? line.charAt(i) : ' ';
            if (c == ' ' && !quoted && depth == 0) {
                if (!word.isEmpty()) out.add(word.charAt(0) == '"' ? JSON.readTree(word.toString()).asText() : word.toString());
                word.setLength(0);
                continue;
            }
            word.append(c);
            if (quoted && c == '\\') word.append(line.charAt(++i));
            else if (c == '"') quoted = !quoted;
            else if (!quoted && (c == '[' || c == '{')) depth++;
            else if (!quoted && (c == ']' || c == '}')) depth--;
        }
        return out;
    }

    /** The words from {@code from} on, taken apart at ";". */
    static List<List<String>> parts(List<String> s, int from) {
        List<List<String>> out = new ArrayList<>(List.of(new ArrayList<>()));
        for (String w : s.subList(from, s.size())) {
            if (w.equals(";")) out.add(new ArrayList<>());
            else out.getLast().add(w);
        }
        return out;
    }

    static int i(String s) {
        return Integer.parseInt(s);
    }

    static float f(String s) {
        return Float.parseFloat(s);
    }

    static double d(String s) {
        return Double.parseDouble(s);
    }

    static boolean on(String s) {
        return s.equals("1");
    }

    /** "-" is none. */
    static String some(String s) {
        return s.equals("-") ? null : s;
    }

    static JsonNode json(String s) {
        try {
            return JSON.readTree(s);
        } catch (IOException e) {
            throw new AssertionError(s, e);
        }
    }

    /** A value; {@code null} removes one. */
    static UiValue value(String s) {
        return s.equals("null") ? null : UiJson.value(json(s));
    }

    static List<String> texts(String s) {
        List<String> out = new ArrayList<>();
        json(s).forEach(n -> out.add(n.asText()));
        return out;
    }

    /** A part of a document as the format has it (all its fields that are not none). */
    static <T> T record(Class<T> type, String s) {
        try (Arena arena = Arena.ofConfined()) {
            WireCodec c = new WireCodec(arena).encode(UiJson.value(json(s)));
            return WireCodec.decode(c.segment(), c.length(), type);
        }
    }

    // ── Digests ──────────────────────────────────────────────────────────

    static String digest(byte[] bytes) {
        try {
            return HexFormat.of().formatHex(MessageDigest.getInstance("SHA-256").digest(bytes), 0, 6);
        } catch (NoSuchAlgorithmException e) {
            throw new AssertionError(e);
        }
    }

    /** Of the written file; after "~" of what the document holds, when the writer refuses it. */
    static String digest(OmuiArchive a) {
        String digest;
        try {
            digest = digest(OmuiWriter.write(a));
        } catch (UiFormatException e) {
            digest = "~" + digest(content(a));
        }
        dump(digest, a);
        return digest;
    }

    private static void dump(String digest, OmuiArchive a) {
        if (DUMP != null) dump(digest, content(a));
    }

    static void dump(String digest, byte[] text) {
        if (DUMP == null) return;
        try {
            Files.write(Path.of(DUMP, digest), text);
        } catch (IOException e) {
            throw new AssertionError(e);
        }
    }

    /** What a document holds: sorted JSON without what is none or empty, and the digests of its files. */
    static byte[] content(OmuiArchive a) {
        OmuiArchive hashed = new OmuiArchive(a.manifest(), a.document(), a.styles(), a.graphs(), a.animations(), a.stateMachines(), a.scripts(),
                a.dependencies(), digests(a.assets()), digests(a.editor()), digests(a.extraEntries()));
        return CanonicalJson.write(compact(WireCodec.value(hashed)));
    }

    private static Map<String, UiBytes> digests(Map<String, UiBytes> files) {
        Map<String, UiBytes> out = new LinkedHashMap<>();
        files.forEach((name, bytes) -> out.put(name, UiBytes.utf8(digest(bytes.toArray()))));
        return out;
    }

    private static UiValue compact(UiValue v) {
        if (v instanceof UiValue.Arr a) {
            return new UiValue.Arr(a.items().stream().map(UiDocFixtures::compact).toList());
        }
        if (!(v instanceof UiValue.Obj o)) return v;
        Map<String, UiValue> out = new TreeMap<>(UiValue.KEY_ORDER);
        o.fields().forEach((key, field) -> {
            UiValue c = compact(field);
            boolean none = c instanceof UiValue.Null || c instanceof UiValue.Arr a && a.items().isEmpty() || c instanceof UiValue.Obj f && f.fields().isEmpty();
            if (!none) out.put(key, c);
        });
        return new UiValue.Obj(out);
    }

    /** JSON with its fields in the order they are in, numbers as canonical JSON has them. */
    static byte[] ordered(JsonNode n) {
        return CanonicalJson.write(inOrder(n));
    }

    private static UiValue inOrder(JsonNode n) {
        if (n.isArray()) {
            List<UiValue> items = new ArrayList<>();
            n.forEach(i -> items.add(inOrder(i)));
            return new UiValue.Arr(items);
        }
        if (!n.isObject()) return UiJson.value(n);
        Map<String, UiValue> fields = new LinkedHashMap<>();
        n.fields().forEachRemaining(e -> fields.put(e.getKey(), inOrder(e.getValue())));
        return new UiValue.Obj(fields);
    }

    static byte[] utf8(String s) {
        return s.getBytes(StandardCharsets.UTF_8);
    }
}
