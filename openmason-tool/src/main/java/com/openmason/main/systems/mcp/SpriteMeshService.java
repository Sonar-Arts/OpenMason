package com.openmason.main.systems.mcp;

import com.openmason.engine.format.omt.OMTArchive;
import com.openmason.engine.format.omt.OMTReader;
import com.openmason.engine.format.omt.OmtCompositor;
import com.openmason.engine.rendering.sprite.SpriteMesh;
import com.openmason.engine.rendering.sprite.SpriteMeshOmo;
import com.openmason.engine.rendering.sprite.SpriteMesher;
import com.openmason.main.systems.io.AssetWriteService;
import com.openmason.main.systems.io.AssetWriteService.WriteOutcome;
import com.openmason.main.systems.io.AssetWriteService.WriteRequest;
import com.openmason.main.systems.io.WriteKind;

import javax.imageio.ImageIO;
import java.awt.image.BufferedImage;
import java.io.ByteArrayInputStream;
import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

/**
 * {@code sprite_mesh}: a sprite (.png, the visible layers of an .omt, or the texture editor's open document) through
 * the native sprite mesher ({@link SpriteMesher}) into an extruded, textured {@code .omo} ({@link SpriteMeshOmo}),
 * written through the write sandbox and optionally opened in the model editor. Glue only: decoding, compositing
 * (the engine's {@link OmtCompositor}) and the file write.
 */
public final class SpriteMeshService {

    /** {@code source} value that reads the texture editor's open document instead of a file. */
    public static final String TEXTURE_EDITOR = "texture_editor";

    private static final String[] DIRECTIONS = {"front", "back", "right", "left", "top", "bottom"};

    private final ModelFileService files;
    private final TextureEditingService texture;
    private final AssetWriteService writes;

    public SpriteMeshService(ModelFileService files, TextureEditingService texture, AssetWriteService writes) {
        this.files = files;
        this.texture = texture;
        this.writes = writes;
    }

    /** The decoded sprite: ARGB pixels, row-major, top row first, plus a name for the model. */
    record Sprite(int width, int height, int[] argb, String name) {
    }

    /**
     * @param source    a .png / .omt path (sandbox grammar) or {@value #TEXTURE_EDITOR}
     * @param output    the .omo to write (required unless dryRun)
     * @param params    mesher parameters
     * @param dryRun    stats only, nothing written
     * @param open      load the written .omo in the model editor
     * @param overwrite acknowledge replacing an existing file
     */
    public Map<String, Object> run(String source, String output, SpriteMesher.Params params, boolean dryRun,
                                   boolean open, boolean overwrite, int timeoutSeconds) {
        if (!SpriteMesher.isAvailable()) {
            throw new IllegalStateException("native_unavailable: " + SpriteMesher.unavailableReason());
        }
        Sprite sprite = load(source);
        SpriteMesh mesh = SpriteMesher.mesh(sprite.argb(), sprite.width(), sprite.height(), params);
        Map<String, Object> out = stats(sprite, mesh);
        if (dryRun) {
            out.put("dry_run", true);
            return out;
        }
        if (output == null || output.isBlank()) {
            throw new IllegalArgumentException("output is required (or dry_run: true)");
        }
        if (mesh.isEmpty()) {
            throw new IllegalArgumentException("empty_sprite: no pixel reaches alpha_threshold "
                    + params.alphaThreshold());
        }
        byte[] omo;
        try {
            omo = SpriteMeshOmo.build(mesh, SpriteMeshOmo.png(sprite.argb(), sprite.width(), sprite.height()),
                    sprite.name());
        } catch (IOException e) {
            throw new IllegalStateException("omo_write_failed: " + e.getMessage(), e);
        }
        WriteOutcome saved = writes.save(WriteRequest.of(WriteKind.OMO, output, false, overwrite, sprite.name())
                .withDetails(List.of("Sprite mesh of " + sprite.name() + ": " + mesh.quadCount() + " quads")), p -> {
                    Files.write(p, omo);
                    return true;
                });
        out.put("save", saved);
        if (saved.ok()) {
            out.put("output", saved.path());
            if (open) {
                out.put("open", files.open(saved.path(), timeoutSeconds));
            }
        }
        return out;
    }

    private Sprite load(String source) {
        if (source == null || source.isBlank()) {
            throw new IllegalArgumentException("source is required (.png, .omt or \"" + TEXTURE_EDITOR + "\")");
        }
        if (TEXTURE_EDITOR.equals(source.trim())) {
            TextureEditingService.Composite c = texture.visibleComposite();
            return new Sprite(c.width(), c.height(), c.argb(), "sprite");
        }
        Path path = writes.sandbox().resolveExisting(source);
        String file = path.getFileName().toString();
        String lower = file.toLowerCase(java.util.Locale.ROOT);
        String name = file.contains(".") ? file.substring(0, file.lastIndexOf('.')) : file;
        try {
            byte[] bytes = Files.readAllBytes(path);
            if (lower.endsWith(".png")) {
                BufferedImage img = ImageIO.read(new ByteArrayInputStream(bytes));
                if (img == null) throw new IllegalArgumentException("unreadable_png: " + path);
                int w = img.getWidth(), h = img.getHeight();
                return new Sprite(w, h, img.getRGB(0, 0, w, h, null, 0, w), name);
            }
            if (lower.endsWith(".omt")) {
                OMTArchive archive = new OMTReader().read(bytes);
                OmtCompositor.Composited c = OmtCompositor.composite(archive, SpriteMeshService::decodePng);
                if (c == null) throw new IllegalArgumentException("empty_texture: " + path + " has no visible layer");
                return new Sprite(c.width(), c.height(), argbOf(c.rgba()), name);
            }
        } catch (IOException e) {
            throw new IllegalArgumentException("read_failed: " + path + ": " + e.getMessage(), e);
        }
        throw new IllegalArgumentException("unsupported_format: " + file + " (sprite_mesh reads .png and .omt)");
    }

    private static Map<String, Object> stats(Sprite sprite, SpriteMesh mesh) {
        Map<String, Object> out = new LinkedHashMap<>();
        out.put("width", sprite.width());
        out.put("height", sprite.height());
        out.put("opaque_pixels", mesh.opaquePixels());
        out.put("quads", mesh.quadCount());
        out.put("triangles", mesh.triangleCount());
        out.put("vertices", mesh.vertexCount());
        Map<String, Integer> byDir = new LinkedHashMap<>();
        for (int d = 0; d < DIRECTIONS.length; d++) byDir.put(DIRECTIONS[d], mesh.quadCount(d));
        out.put("quads_by_direction", byDir);
        out.put("bounds", Map.of("min", mesh.boundsMin(), "max", mesh.boundsMax()));
        return out;
    }

    /**
     * ImageIO, as OmfxSprite does: the engine's STB decoder (PngTextureUploader.decode) aborted the tool's test JVM
     * in stbi_image_free ("free(): invalid pointer").
     */
    private static OmtCompositor.PngDecoder.Decoded decodePng(byte[] png) {
        try {
            BufferedImage img = ImageIO.read(new ByteArrayInputStream(png));
            if (img == null) return null;
            int w = img.getWidth(), h = img.getHeight();
            int[] argb = img.getRGB(0, 0, w, h, null, 0, w);
            byte[] rgba = new byte[argb.length * 4];
            for (int i = 0; i < argb.length; i++) {
                int p = argb[i];
                rgba[4 * i] = (byte) (p >> 16);
                rgba[4 * i + 1] = (byte) (p >> 8);
                rgba[4 * i + 2] = (byte) p;
                rgba[4 * i + 3] = (byte) (p >>> 24);
            }
            return new OmtCompositor.PngDecoder.Decoded(w, h, rgba);
        } catch (IOException e) {
            return null;
        }
    }

    private static int[] argbOf(byte[] rgba) {
        int[] argb = new int[rgba.length / 4];
        for (int i = 0; i < argb.length; i++) {
            argb[i] = (rgba[4 * i + 3] & 0xFF) << 24 | (rgba[4 * i] & 0xFF) << 16 | (rgba[4 * i + 1] & 0xFF) << 8
                    | (rgba[4 * i + 2] & 0xFF);
        }
        return argb;
    }
}
