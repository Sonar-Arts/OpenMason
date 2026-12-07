package com.openmason.engine.format.omt;

import org.junit.jupiter.api.Test;

import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.Random;
import java.util.stream.Stream;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;
import java.util.zip.ZipOutputStream;

import static org.junit.jupiter.api.Assertions.assertArrayEquals;
import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertNotNull;
import static org.junit.jupiter.api.Assertions.assertNull;
import static org.junit.jupiter.api.Assertions.assertThrows;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;

/**
 * OpenMason #3 (Cenda C1b): {@code .omt} reading, writing and layer compositing are native. Oracles = the Java
 * reader and compositor they replaced, frozen as {@link FrozenOmtReader} and {@link FrozenOmtCompositor}, and for
 * the writer the archives themselves (every fixture was written by the Java {@code OMTSerializer}). Corpus = every
 * {@code .omt} file and every {@code .omt} entry of every archive under the fixtures (nested archives included),
 * plus {@code -Dopenmason.omt.parity.extra=<dir>[:<dir>...]} (a game checkout's shipped assets).
 */
class OmtNativeParityTest {

    private static final Path FIXTURES = Path.of("../../test-fixtures/stonebreak/resources");

    private static Map<String, byte[]> corpus() throws IOException {
        List<Path> roots = new ArrayList<>(List.of(FIXTURES));
        for (String dir : System.getProperty("openmason.omt.parity.extra", "").split(java.io.File.pathSeparator)) {
            if (!dir.isBlank()) roots.add(Path.of(dir));
        }
        Map<String, byte[]> textures = new LinkedHashMap<>();
        for (Path root : roots) {
            if (!Files.isDirectory(root)) continue;
            List<Path> files;
            try (Stream<Path> walk = Files.walk(root)) {
                files = walk.filter(Files::isRegularFile).sorted().toList();
            }
            for (Path file : files) {
                byte[] data = Files.readAllBytes(file);
                if (file.toString().endsWith(".omt")) textures.put(file.toString(), data);
                else if (isZip(data)) collect(file.toString(), data, textures);
            }
        }
        return textures;
    }

    private static boolean isZip(byte[] d) {
        return d.length > 4 && d[0] == 'P' && d[1] == 'K' && d[2] == 3 && d[3] == 4;
    }

    private static void collect(String where, byte[] archive, Map<String, byte[]> textures) throws IOException {
        for (Map.Entry<String, byte[]> e : unzip(archive).entrySet()) {
            String at = where + "!" + e.getKey();
            if (e.getKey().endsWith(".omt")) textures.put(at, e.getValue());
            else if (isZip(e.getValue())) collect(at, e.getValue(), textures);
        }
    }

    private static Map<String, byte[]> unzip(byte[] archive) throws IOException {
        Map<String, byte[]> out = new LinkedHashMap<>();
        try (ZipInputStream in = new ZipInputStream(new ByteArrayInputStream(archive))) {
            ZipEntry e;
            while ((e = in.getNextEntry()) != null) out.put(e.getName(), in.readAllBytes());
        }
        return out;
    }

    private static byte[] zip(Map<String, byte[]> entries) throws IOException {
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        try (ZipOutputStream zip = new ZipOutputStream(out)) {
            for (Map.Entry<String, byte[]> e : entries.entrySet()) {
                zip.putNextEntry(new ZipEntry(e.getKey()));
                zip.write(e.getValue());
                zip.closeEntry();
            }
        }
        return out.toByteArray();
    }

    private static void assertSameArchive(OMTArchive a, OMTArchive b, String where) {
        assertEquals(a.canvasSize(), b.canvasSize(), where);
        assertEquals(a.activeLayerIndex(), b.activeLayerIndex(), where + " active layer");
        assertEquals(a.layers().size(), b.layers().size(), where + " layers");
        for (int i = 0; i < a.layers().size(); i++) {
            OMTArchive.Layer x = a.layers().get(i), y = b.layers().get(i);
            String lw = where + " layer " + i;
            assertEquals(x.name(), y.name(), lw);
            assertEquals(x.visible(), y.visible(), lw + " visible");
            assertEquals(Float.floatToRawIntBits(x.opacity()), Float.floatToRawIntBits(y.opacity()), lw + " opacity");
            assertArrayEquals(x.pngBytes(), y.pngBytes(), lw + " png");
        }
    }

    @Test
    void everyTextureReadsExactlyAsTheFrozenJavaReaderReadIt() throws IOException {
        assumeTrue(OmtDocument.isAvailable(), "Cenda library not available");
        assumeTrue(Files.isDirectory(FIXTURES), "fixtures missing at " + FIXTURES.toAbsolutePath());
        Map<String, byte[]> textures = corpus();
        FrozenOmtReader frozen = new FrozenOmtReader();
        OMTReader reader = new OMTReader();
        int read = 0, refused = 0;
        for (Map.Entry<String, byte[]> e : textures.entrySet()) {
            OMTArchive expected;
            try {
                expected = frozen.read(e.getValue());
            } catch (IOException | RuntimeException oldRefusal) {
                // What the Java reader refused (no layers ...) the binding refuses too.
                assertThrows(Exception.class, () -> reader.read(e.getValue()), e.getKey());
                refused++;
                continue;
            }
            assertSameArchive(expected, reader.read(e.getValue()), e.getKey());
            assertSameArchive(expected, reader.read(new ByteArrayInputStream(e.getValue())), e.getKey() + " (stream)");
            read++;
        }
        System.out.println("[omt-parity] " + read + " textures read identically, " + refused + " refused by both");
        assertTrue(read > 50, "only " + read + " textures");
    }

    /**
     * The native writer against the Java {@code OMTSerializer} that wrote the corpus: after a native read and write
     * every entry is back under its name, in its place, byte for byte (the manifest included).
     */
    @Test
    void everyTextureIsWrittenBackEntryForEntry() throws IOException {
        assumeTrue(OmtDocument.isAvailable(), "Cenda library not available");
        assumeTrue(Files.isDirectory(FIXTURES), "fixtures missing at " + FIXTURES.toAbsolutePath());
        int total = 0, relaid = 0;
        for (Map.Entry<String, byte[]> e : corpus().entrySet()) {
            byte[] written;
            try (OmtDocument doc = OmtDocument.read(e.getValue())) {
                written = doc.write();
            }
            Map<String, byte[]> before = unzip(e.getValue()), after = unzip(written);
            assertEquals(new ArrayList<>(before.keySet()), new ArrayList<>(after.keySet()), e.getKey() + " entries");
            for (Map.Entry<String, byte[]> entry : before.entrySet()) {
                byte[] was = entry.getValue(), now = after.get(entry.getKey());
                String at = e.getKey() + "!" + entry.getKey();
                if (entry.getKey().equals("manifest.json") && !java.util.Arrays.equals(was, now)) {
                    // Not the Java serializer's layout (a script wrote this one): the same values, re-laid out.
                    assertSameJson(JSON.readTree(was), JSON.readTree(now), at);
                    relaid++;
                } else {
                    assertArrayEquals(was, now, at);
                }
            }
            try (OmtDocument doc = OmtDocument.read(written)) {
                assertArrayEquals(written, doc.write(), e.getKey() + " (fixed point)");
            }
            total++;
        }
        System.out.println("[omt-parity] " + total + " textures written back entry for entry; " + (total - relaid)
            + " manifests byte-identical, " + relaid + " not in the Java serializer's layout (same values)");
        assertTrue(total - relaid > 50, "only " + (total - relaid) + " byte-identical manifests");
    }

    /** Same members in the same order with the same values; numbers by value (1 and 1.0 are one opacity). */
    private static void assertSameJson(com.fasterxml.jackson.databind.JsonNode a, com.fasterxml.jackson.databind.JsonNode b,
                                       String where) {
        if (a.isNumber() && b.isNumber()) {
            assertEquals((float) a.asDouble(), (float) b.asDouble(), where);
        } else if (a.isObject() && b.isObject()) {
            List<String> ka = new ArrayList<>(), kb = new ArrayList<>();
            a.fieldNames().forEachRemaining(ka::add);
            b.fieldNames().forEachRemaining(kb::add);
            assertEquals(ka, kb, where + " keys");
            for (String k : ka) assertSameJson(a.get(k), b.get(k), where + "." + k);
        } else if (a.isArray() && b.isArray()) {
            assertEquals(a.size(), b.size(), where + " length");
            for (int i = 0; i < a.size(); i++) assertSameJson(a.get(i), b.get(i), where + "[" + i + "]");
        } else {
            assertEquals(a, b, where);
        }
    }

    private static final com.fasterxml.jackson.databind.ObjectMapper JSON = new com.fasterxml.jackson.databind.ObjectMapper();

    @Test
    void theDocumentCarriesTheWholeFile() throws IOException {
        assumeTrue(OmtDocument.isAvailable(), "Cenda library not available");
        byte[] bytes;
        try (OmtDocument doc = OmtDocument.create()) {
            assertEquals("1.0", doc.version());
            doc.setInfo(new OmtDocument.Info(4, 2, 1, false));
            doc.setLayers(List.of(
                new OmtDocument.Layer("Base", "layer_0.png", new byte[]{1, 2, 3, 4, 5, 6, 7, 8}, 1f, true),
                new OmtDocument.Layer("Paint \"over\"", "layer_1.png", new byte[]{4, 5, 6, 7, 8, 9}, 0.25f, false)));
            doc.setFaceMappings(List.of(new OmtDocument.FaceMapping(3, 7, 0f, 0.25f, 0.5f, 1f, 90)));
            doc.setMaterials(List.of(new OmtDocument.Material(7, "Gold", "OPAQUE", "material_7.png")));
            doc.setEntry("material_7.png", new byte[]{9, 9, 9, 9, 9});
            assertThrows(IllegalArgumentException.class, () -> doc.setEntry("layer_0.png", new byte[]{1}));
            bytes = doc.write();
        }
        assertEquals(List.of("manifest.json", "layer_0.png", "layer_1.png", "material_7.png"),
            new ArrayList<>(unzip(bytes).keySet()));
        try (OmtDocument doc = OmtDocument.read(bytes)) {
            assertEquals(new OmtDocument.Info(4, 2, 1, false), doc.info());
            List<OmtDocument.Layer> layers = doc.layers();
            assertEquals(2, layers.size());
            assertEquals("Paint \"over\"", layers.get(1).name());
            assertEquals(0.25f, layers.get(1).opacity());
            assertTrue(!layers.get(1).visible());
            assertArrayEquals(new byte[]{4, 5, 6, 7, 8, 9}, layers.get(1).png());
            assertEquals(List.of(new OmtDocument.FaceMapping(3, 7, 0f, 0.25f, 0.5f, 1f, 90)), doc.faceMappings());
            assertEquals(List.of(new OmtDocument.Material(7, "Gold", "OPAQUE", "material_7.png")), doc.materials());
            assertArrayEquals(new byte[]{9, 9, 9, 9, 9}, doc.entry("material_7.png"));
            assertNull(doc.entry("nope.png"));
            doc.setEntry("material_7.png", null);
            assertTrue(doc.entries().isEmpty());
        }
        // The layer-only view of the same file.
        OMTArchive view = new OMTReader().read(bytes);
        assertEquals(new OMTArchive.CanvasSize(4, 2), view.canvasSize());
        assertEquals(1, view.activeLayerIndex());
    }

    /**
     * Entries of 1 to 3 bytes: the native zip writer used to store them with a data descriptor, which
     * {@link ZipInputStream} refuses ("only DEFLATED entries can have EXT descriptor").
     */
    @Test
    void tinyEntriesStayReadableByJavaStreamReaders() throws IOException {
        assumeTrue(OmtDocument.isAvailable(), "Cenda library not available");
        byte[] bytes;
        try (OmtDocument doc = OmtDocument.create()) {
            doc.setLayers(List.of(new OmtDocument.Layer("Base", "layer_0.png", new byte[]{7}, 1f, true)));
            doc.setEntry("empty.bin", new byte[0]);
            doc.setEntry("one.bin", new byte[]{1});
            doc.setEntry("two.json", "{}".getBytes(StandardCharsets.UTF_8));
            doc.setEntry("three.bin", new byte[]{1, 2, 3});
            bytes = doc.write();
        }
        Map<String, byte[]> entries = unzip(bytes);
        assertArrayEquals(new byte[]{7}, entries.get("layer_0.png"));
        assertArrayEquals(new byte[0], entries.get("empty.bin"));
        assertArrayEquals(new byte[]{1}, entries.get("one.bin"));
        assertArrayEquals("{}".getBytes(StandardCharsets.UTF_8), entries.get("two.json"));
        assertArrayEquals(new byte[]{1, 2, 3}, entries.get("three.bin"));
        try (OmtDocument doc = OmtDocument.read(bytes)) {
            assertArrayEquals(new byte[]{1, 2, 3}, doc.entry("three.bin"));
            assertArrayEquals(new byte[]{7}, doc.layers().get(0).png());
        }
    }

    @Test
    void brokenTexturesAreRefused() throws IOException {
        assumeTrue(OmtDocument.isAvailable(), "Cenda library not available");
        OMTReader reader = new OMTReader();
        assertThrows(IOException.class, () -> reader.read((byte[]) null));
        assertThrows(IOException.class, () -> reader.read(new byte[0]));
        assertThrows(IOException.class, () -> reader.read("not a zip".getBytes(StandardCharsets.UTF_8)));
        assertThrows(IOException.class, () -> reader.read(zip(Map.of("other.json", "{}".getBytes()))));
        assertThrows(IOException.class, () -> reader.read(zip(Map.of("manifest.json", "{".getBytes()))));
        // No canvas, no layers, a layer whose PNG is not in the archive.
        assertThrows(IOException.class, () -> reader.read(zip(Map.of("manifest.json",
            "{\"layers\":[{\"name\":\"a\",\"visible\":true,\"opacity\":1,\"dataFile\":\"layer_0.png\"}]}".getBytes()))));
        assertThrows(IOException.class, () -> reader.read(zip(Map.of("manifest.json",
            "{\"canvasSize\":{\"width\":2,\"height\":2},\"layers\":[]}".getBytes()))));
        assertThrows(IOException.class, () -> reader.read(zip(Map.of("manifest.json",
            ("{\"canvasSize\":{\"width\":2,\"height\":2},\"layers\":[{\"name\":\"a\",\"visible\":true,\"opacity\":1,"
                + "\"dataFile\":\"layer_0.png\"}]}").getBytes()))));
        // The active layer is clamped into the list, as before.
        Map<String, byte[]> ok = new LinkedHashMap<>();
        ok.put("manifest.json", ("{\"canvasSize\":{\"width\":2,\"height\":2},\"layers\":[{\"name\":\"a\",\"visible\":true,"
            + "\"opacity\":1,\"dataFile\":\"layer_0.png\"}],\"activeLayerIndex\":9}").getBytes());
        ok.put("layer_0.png", new byte[]{1});
        assertSameArchive(new FrozenOmtReader().read(zip(ok)), reader.read(zip(ok)), "clamped");
    }

    /** Layer stacks of random pixels, opacities (also out of range) and visibility: the native blend, bit for bit. */
    @Test
    void compositingMatchesTheFrozenJavaCompositorBitForBit() {
        assumeTrue(OmtDocument.isAvailable(), "Cenda library not available");
        Random random = new Random(20261207L);
        int stacks = 0;
        for (int round = 0; round < 400; round++) {
            int w = 1 + random.nextInt(24), h = 1 + random.nextInt(24);
            int count = 1 + random.nextInt(6);
            List<OMTArchive.Layer> layers = new ArrayList<>();
            for (int l = 0; l < count; l++) {
                // The "PNG" is the raw pixels: the decoder below hands them back (a wrong-sized one now and then).
                boolean wrongSize = random.nextInt(12) == 0;
                byte[] px = new byte[(wrongSize ? w * h + 1 : w * h) * 4];
                random.nextBytes(px);
                switch (random.nextInt(5)) {
                    case 0 -> { for (int i = 3; i < px.length; i += 4) px[i] = (byte) 255; }
                    case 1 -> { for (int i = 3; i < px.length; i += 4) px[i] = (byte) (random.nextBoolean() ? 0 : 255); }
                    case 2 -> { for (int i = 3; i < px.length; i += 4) px[i] = (byte) random.nextInt(4); }
                    default -> { }
                }
                float opacity = switch (random.nextInt(6)) {
                    case 0 -> 1f;
                    case 1 -> 0f;
                    case 2 -> 0.5f;
                    default -> random.nextFloat();
                };
                layers.add(new OMTArchive.Layer("l" + l, random.nextInt(8) != 0, opacity, px));
            }
            OMTArchive archive = new OMTArchive(new OMTArchive.CanvasSize(w, h), layers, 0);
            OmtCompositor.PngDecoder decoder = png -> png.length == w * h * 4
                ? new OmtCompositor.PngDecoder.Decoded(w, h, png)
                : new OmtCompositor.PngDecoder.Decoded(w, h + 1, png);
            OmtCompositor.Composited expected = FrozenOmtCompositor.composite(archive, decoder);
            OmtCompositor.Composited actual = OmtCompositor.composite(archive, decoder);
            if (expected == null) {
                assertNull(actual, "round " + round);
                continue;
            }
            assertNotNull(actual, "round " + round);
            assertEquals(expected.width(), actual.width());
            assertEquals(expected.height(), actual.height());
            assertArrayEquals(expected.rgba(), actual.rgba(), "round " + round);
            stacks++;
        }
        assertTrue(stacks > 300, "only " + stacks + " stacks compared");
    }
}
