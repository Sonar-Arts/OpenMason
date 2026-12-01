package com.openmason.main.systems.mcp;

import com.openmason.engine.format.omo.OMOFormat;
import com.openmason.engine.format.omo.OmoDocument;
import com.openmason.engine.rendering.sprite.SpriteMesher;
import com.openmason.main.systems.io.AssetWriteService;
import com.openmason.main.systems.io.WritePolicy;
import com.openmason.main.systems.io.WriteRoots;
import com.openmason.main.systems.io.WriteSandbox;
import com.openmason.main.systems.threading.MainThreadExecutor;
import org.junit.jupiter.api.BeforeEach;
import org.junit.jupiter.api.Tag;
import org.junit.jupiter.api.Test;
import org.junit.jupiter.api.io.TempDir;

import javax.imageio.ImageIO;
import java.awt.image.BufferedImage;
import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.Map;
import java.util.zip.ZipEntry;
import java.util.zip.ZipOutputStream;

import static org.junit.jupiter.api.Assertions.assertArrayEquals;
import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertFalse;
import static org.junit.jupiter.api.Assertions.assertThrows;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;

/**
 * {@code sprite_mesh}'s service: .png and layered .omt sources, dry runs, the sandboxed write of the .omo. Native-gated
 * (the mesher has no Java fallback). No editor: the model editor is only needed for {@code open}.
 */
@Tag("integration")
class SpriteMeshServiceTest {

    private static final int O = 0xFF8844CC;

    @TempDir
    Path tmp;

    private Path project;
    private SpriteMeshService service;

    @BeforeEach
    void setUp() throws IOException {
        assumeTrue(SpriteMesher.isAvailable(), () -> "native sprite mesher: " + SpriteMesher.unavailableReason());
        project = Files.createDirectories(tmp.resolve("proj"));
        AssetWriteService writes = new AssetWriteService(null,
                new WriteSandbox(WriteRoots.of(project, null, tmp.resolve("exports"))), () -> WritePolicy.ASK_RISKY);
        MainThreadExecutor.bindToCurrentThread();
        service = new SpriteMeshService(null, null, writes);
    }

    /** 3 x 2: an opaque top row and one opaque pixel bottom-left. */
    private static BufferedImage sprite() {
        BufferedImage img = new BufferedImage(3, 2, BufferedImage.TYPE_INT_ARGB);
        img.setRGB(0, 0, O);
        img.setRGB(1, 0, O);
        img.setRGB(2, 0, O);
        img.setRGB(0, 1, O);
        return img;
    }

    private static byte[] png(BufferedImage img) throws IOException {
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        ImageIO.write(img, "png", out);
        return out.toByteArray();
    }

    @Test
    void dryRunReportsStatsAndWritesNothing() throws IOException {
        Files.write(project.resolve("sword.png"), png(sprite()));
        Map<String, Object> out = service.run("project:sword.png", null, SpriteMesher.Params.voxelCompatible(),
                true, false, false, 0);
        assertEquals(true, out.get("dry_run"));
        assertEquals(4, out.get("opaque_pixels"));
        // Front: the top row, then (0,1) = 2 rectangles; back 2; walls: right 2, left 1, top 1, bottom 2.
        assertEquals(10, out.get("quads"));
        assertEquals(20, out.get("triangles"));
        @SuppressWarnings("unchecked")
        Map<String, Integer> byDir = (Map<String, Integer>) out.get("quads_by_direction");
        assertEquals(Map.of("front", 2, "back", 2, "right", 2, "left", 1, "top", 1, "bottom", 2), byDir);
        try (var files = Files.list(project)) {
            assertEquals(1, files.count(), "nothing written");
        }
    }

    @Test
    void layeredOmtIsCompositedAndWrittenAsOmo() throws Exception {
        // Two visible layers: the top row on the bottom layer, the lower pixel on the upper one; a hidden layer that
        // would fill everything.
        BufferedImage top = new BufferedImage(3, 2, BufferedImage.TYPE_INT_ARGB);
        top.setRGB(0, 0, O);
        top.setRGB(1, 0, O);
        top.setRGB(2, 0, O);
        BufferedImage lower = new BufferedImage(3, 2, BufferedImage.TYPE_INT_ARGB);
        lower.setRGB(0, 1, O);
        BufferedImage full = new BufferedImage(3, 2, BufferedImage.TYPE_INT_ARGB);
        for (int y = 0; y < 2; y++) for (int x = 0; x < 3; x++) full.setRGB(x, y, O);
        Files.write(project.resolve("sword.omt"), omt(png(top), png(lower), png(full)));

        Map<String, Object> out = service.run("project:sword.omt", "project:items/sword",
                SpriteMesher.Params.voxelCompatible(), false, false, false, 0);
        assertEquals(10, out.get("quads"));
        AssetWriteService.WriteOutcome saved = (AssetWriteService.WriteOutcome) out.get("save");
        assertTrue(saved.ok(), saved.message());
        Path written = Path.of(saved.path());
        assertTrue(written.endsWith(Path.of("items", "sword.omo")));
        try (OmoDocument doc = OmoDocument.read(Files.readAllBytes(written))) {
            assertEquals("sword", doc.objectName());
            OMOFormat.MeshData mesh = doc.mesh();
            assertEquals(40, mesh.getVertexCount());
            assertEquals(10, doc.faceMappings().size());
            assertEquals(1, doc.materials().size());
            BufferedImage image = ImageIO.read(new java.io.ByteArrayInputStream(
                    doc.materialImages().get("material_1.png")));
            assertArrayEquals(sprite().getRGB(0, 0, 3, 2, null, 0, 3), image.getRGB(0, 0, 3, 2, null, 0, 3));
        }
    }

    @Test
    void refusesWhatItCannotRead() throws IOException {
        Files.writeString(project.resolve("notes.txt"), "x");
        IllegalArgumentException e = assertThrows(IllegalArgumentException.class,
                () -> service.run("project:notes.txt", null, SpriteMesher.Params.voxelCompatible(), true, false,
                        false, 0));
        assertTrue(e.getMessage().startsWith("unsupported_format"), e.getMessage());
        Files.write(project.resolve("clear.png"), png(new BufferedImage(2, 2, BufferedImage.TYPE_INT_ARGB)));
        e = assertThrows(IllegalArgumentException.class, () -> service.run("project:clear.png", "project:clear",
                SpriteMesher.Params.voxelCompatible(), false, false, false, 0));
        assertTrue(e.getMessage().startsWith("empty_sprite"), e.getMessage());
        assertFalse(Files.exists(project.resolve("clear.omo")));
        assertThrows(IllegalArgumentException.class, () -> service.run("project:missing.png", null,
                SpriteMesher.Params.voxelCompatible(), true, false, false, 0));
    }

    /** A minimal .omt: three layers, the last one hidden. */
    private static byte[] omt(byte[] layer0, byte[] layer1, byte[] hidden) throws IOException {
        String manifest = """
                {"version":"1.0","canvasSize":{"width":3,"height":2},"activeLayerIndex":0,"layers":[
                {"name":"a","visible":true,"opacity":1.0,"dataFile":"layer_0.png"},
                {"name":"b","visible":true,"opacity":1.0,"dataFile":"layer_1.png"},
                {"name":"c","visible":false,"opacity":1.0,"dataFile":"layer_2.png"}]}""";
        ByteArrayOutputStream bytes = new ByteArrayOutputStream();
        try (ZipOutputStream zip = new ZipOutputStream(bytes)) {
            zip.putNextEntry(new ZipEntry("manifest.json"));
            zip.write(manifest.getBytes(StandardCharsets.UTF_8));
            byte[][] layers = {layer0, layer1, hidden};
            for (int i = 0; i < layers.length; i++) {
                zip.putNextEntry(new ZipEntry("layer_" + i + ".png"));
                zip.write(layers[i]);
            }
        }
        return bytes.toByteArray();
    }
}
