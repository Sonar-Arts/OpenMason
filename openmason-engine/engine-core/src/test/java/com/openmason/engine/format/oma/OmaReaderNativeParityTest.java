package com.openmason.engine.format.oma;

import com.openmason.engine.anim.AnimClipDocument;
import com.openmason.engine.anim.CendaAnimClip;
import org.joml.Vector3f;
import org.junit.jupiter.api.Test;

import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.stream.Stream;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;
import java.util.zip.ZipOutputStream;

import static org.junit.jupiter.api.Assertions.assertArrayEquals;
import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertThrows;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;

/**
 * OpenMason #2 (Cenda C1a): {@link OMAReader} reads {@code .omanim} through the native codec. Parity oracle = the
 * Java parser it replaced, frozen as {@link FrozenOmaReader}. Corpus = every clip inside every fixture SBE and SBO
 * (nested archives included), plus the clips under {@code -Dopenmason.oma.parity.extra=<dir>[:<dir>...]} (a game
 * checkout's shipped assets).
 */
class OmaReaderNativeParityTest {

    private static final Path FIXTURES = Path.of("../../test-fixtures/stonebreak/resources");

    /** Every {@code .omanim} under the roots, by a readable location; archives are searched recursively. */
    private static Map<String, byte[]> corpus() throws IOException {
        List<Path> roots = new ArrayList<>(List.of(FIXTURES));
        String extra = System.getProperty("openmason.oma.parity.extra", "");
        for (String dir : extra.split(java.io.File.pathSeparator)) {
            if (!dir.isBlank()) roots.add(Path.of(dir));
        }
        Map<String, byte[]> clips = new LinkedHashMap<>();
        for (Path root : roots) {
            if (!Files.isDirectory(root)) continue;
            List<Path> files;
            try (Stream<Path> walk = Files.walk(root)) {
                files = walk.filter(Files::isRegularFile).sorted().toList();
            }
            for (Path file : files) {
                String name = file.getFileName().toString();
                if (name.endsWith(".omanim")) clips.put(file.toString(), Files.readAllBytes(file));
                else if (name.endsWith(".sbe") || name.endsWith(".sbo")) collect(file.toString(), Files.readAllBytes(file), clips);
            }
        }
        return clips;
    }

    private static void collect(String where, byte[] archive, Map<String, byte[]> clips) throws IOException {
        try (ZipInputStream in = new ZipInputStream(new ByteArrayInputStream(archive))) {
            ZipEntry e;
            while ((e = in.getNextEntry()) != null) {
                byte[] data = in.readAllBytes();
                String at = where + "!" + e.getName();
                if (e.getName().endsWith(".omanim")) clips.put(at, data);
                else if (data.length > 4 && data[0] == 'P' && data[1] == 'K' && data[2] == 3 && data[3] == 4) collect(at, data, clips);
            }
        }
    }

    private static void assertBits(float expected, float actual, String what) {
        assertEquals(Float.floatToRawIntBits(expected), Float.floatToRawIntBits(actual), what + ": " + expected + " vs " + actual);
    }

    private static void assertVec(Vector3f a, Vector3f b, String what) {
        assertBits(a.x, b.x, what + ".x");
        assertBits(a.y, b.y, what + ".y");
        assertBits(a.z, b.z, what + ".z");
    }

    /** Everything the frozen reader produced, bit for bit (it never read morph tracks, so they are not compared). */
    private static void assertSameClip(ParsedAnimClip a, ParsedAnimClip b, String where) {
        assertEquals(a.name(), b.name(), where);
        assertBits(a.fps(), b.fps(), where + " fps");
        assertBits(a.duration(), b.duration(), where + " duration");
        assertEquals(a.loop(), b.loop(), where + " loop");
        assertEquals(a.layer().type(), b.layer().type(), where + " layer type");
        assertEquals(a.layer().maskParts(), b.layer().maskParts(), where + " mask");
        assertBits(a.layer().fadeInSeconds(), b.layer().fadeInSeconds(), where + " fadeIn");
        assertBits(a.layer().fadeOutSeconds(), b.layer().fadeOutSeconds(), where + " fadeOut");
        assertEquals(a.layer().priority(), b.layer().priority(), where + " priority");
        assertEquals(a.tracks().size(), b.tracks().size(), where + " tracks");
        for (int t = 0; t < a.tracks().size(); t++) {
            ParsedAnimTrack x = a.tracks().get(t), y = b.tracks().get(t);
            String tw = where + " track " + t;
            assertEquals(x.partId(), y.partId(), tw);
            assertEquals(x.partName(), y.partName(), tw);
            assertEquals(x.keyframes().size(), y.keyframes().size(), tw);
            for (int k = 0; k < x.keyframes().size(); k++) {
                ParsedKeyframe p = x.keyframes().get(k), q = y.keyframes().get(k);
                String kw = tw + " key " + k;
                assertBits(p.time(), q.time(), kw + " time");
                assertVec(p.position(), q.position(), kw + " position");
                assertVec(p.rotation(), q.rotation(), kw + " rotation");
                assertVec(p.scale(), q.scale(), kw + " scale");
                assertEquals(Easing.fromString(p.easing()), Easing.fromString(q.easing()), kw + " easing");
            }
        }
    }

    @Test
    void everyClipReadsExactlyAsTheFrozenJavaReaderReadIt() throws IOException {
        assumeTrue(CendaAnimClip.isAvailable(), "Cenda library not available");
        assumeTrue(Files.isDirectory(FIXTURES), "fixtures missing at " + FIXTURES.toAbsolutePath());
        Map<String, byte[]> clips = corpus();
        FrozenOmaReader frozen = new FrozenOmaReader();
        OMAReader reader = new OMAReader();
        int withMorphs = 0;
        for (Map.Entry<String, byte[]> e : clips.entrySet()) {
            ParsedAnimClip now = reader.read(e.getValue());
            assertSameClip(frozen.read(e.getValue()), now, e.getKey());
            assertSameClip(frozen.read(e.getValue()), reader.read(new ByteArrayInputStream(e.getValue())), e.getKey() + " (stream)");
            if (!now.morphTracks().isEmpty()) withMorphs++;
        }
        System.out.println("[oma-parity] " + clips.size() + " clips, " + withMorphs + " with morph tracks");
        assertTrue(clips.size() > 50, "only " + clips.size() + " clips");
    }

    /** #2 acceptance: a clip the native writer wrote comes back byte for byte (the written form is a fixed point). */
    @Test
    void theNativeWriterIsAFixedPointForEveryClip() throws IOException {
        assumeTrue(CendaAnimClip.isAvailable(), "Cenda library not available");
        assumeTrue(Files.isDirectory(FIXTURES), "fixtures missing at " + FIXTURES.toAbsolutePath());
        int already = 0, total = 0;
        for (Map.Entry<String, byte[]> e : corpus().entrySet()) {
            byte[] once;
            try (AnimClipDocument doc = AnimClipDocument.read(e.getValue())) {
                once = doc.write();
            }
            try (AnimClipDocument doc = AnimClipDocument.read(once)) {
                assertArrayEquals(once, doc.write(), e.getKey());
            }
            if (Arrays.equals(once, e.getValue())) already++;
            total++;
        }
        System.out.println("[oma-parity] " + already + " of " + total + " clips are already in the native writer's form");
    }

    @Test
    void brokenArchivesFailAsParseErrors() throws IOException {
        assumeTrue(CendaAnimClip.isAvailable(), "Cenda library not available");
        OMAReader reader = new OMAReader();
        assertThrows(OMAReader.OMAParseException.class, () -> reader.read((byte[]) null));
        assertThrows(OMAReader.OMAParseException.class, () -> reader.read(new byte[0]));
        assertThrows(OMAReader.OMAParseException.class, () -> reader.read("not a zip".getBytes(StandardCharsets.UTF_8)));
        assertThrows(OMAReader.OMAParseException.class, () -> reader.read(zip(Map.of("other.json", "{}"))));
        assertThrows(OMAReader.OMAParseException.class, () -> reader.read(zip(Map.of("manifest.json", "{"))));
        assertThrows(OMAReader.OMAParseException.class, () -> reader.read(zip(Map.of("manifest.json",
            "{\"tracks\":[{\"partId\":\"a\",\"dataFile\":\"track_a.json\"}]}"))));
        assertThrows(OMAReader.OMAParseException.class, () -> reader.read(zip(Map.of("manifest.json",
            "{\"tracks\":[{\"partName\":\"a\"}]}"))));

        // The defaults of a bare manifest are the old reader's.
        byte[] bare = zip(Map.of("manifest.json", "{}"));
        assertSameClip(new FrozenOmaReader().read(bare), reader.read(bare), "bare manifest");
    }

    private static byte[] zip(Map<String, String> entries) throws IOException {
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        try (ZipOutputStream zip = new ZipOutputStream(out)) {
            for (Map.Entry<String, String> e : entries.entrySet()) {
                zip.putNextEntry(new ZipEntry(e.getKey()));
                zip.write(e.getValue().getBytes(StandardCharsets.UTF_8));
                zip.closeEntry();
            }
        }
        return out.toByteArray();
    }
}
