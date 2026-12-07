package com.openmason.main.systems.menus.textureCreator.io;

import com.openmason.engine.format.omt.OmtDocument;
import com.openmason.main.systems.menus.textureCreator.canvas.PixelCanvas;
import com.openmason.main.systems.menus.textureCreator.layers.Layer;
import com.openmason.main.systems.menus.textureCreator.layers.LayerManager;
import org.lwjgl.BufferUtils;
import org.lwjgl.stb.STBImageWrite;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.IOException;
import java.nio.ByteBuffer;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.StandardCopyOption;
import java.util.ArrayList;
import java.util.List;
import java.util.Map;

/**
 * Serializer for Open Mason Texture (.OMT) file format.
 *
 * Creates a ZIP-based container with:
 * - manifest.json: Metadata about canvas and layers
 * - layer_N.png: PNG image for each layer
 *
 * Follows SOLID principles:
 * - Single Responsibility: Only handles .OMT file writing
 * - Uses TextureExporter pattern for PNG encoding
 *
 * @author Open Mason Team
 */
public class OMTSerializer {

    private static final Logger logger = LoggerFactory.getLogger(OMTSerializer.class);

    /**
     * Save LayerManager state to .OMT file (no face mapping or material data).
     *
     * @param layerManager layer manager to save
     * @param filePath output file path
     * @return true if save succeeded
     */
    public boolean save(LayerManager layerManager, String filePath) {
        return save(layerManager, List.of(), List.of(), Map.of(), filePath);
    }

    /**
     * Save LayerManager state with face UV mappings and materials to .OMT file.
     *
     * @param layerManager      layer manager to save
     * @param faceMappings      per-face UV mapping entries
     * @param materials         material definition entries
     * @param materialTextures  material textures keyed by materialId
     * @param filePath          output file path
     * @return true if save succeeded
     */
    public boolean save(LayerManager layerManager,
                        List<OMTFormat.FaceMappingInfo> faceMappings,
                        List<OMTFormat.MaterialInfo> materials,
                        Map<Integer, PixelCanvas> materialTextures,
                        String filePath) {
        if (layerManager == null) {
            logger.error("Cannot save null layer manager");
            return false;
        }

        if (filePath == null || filePath.trim().isEmpty()) {
            logger.error("Invalid file path");
            return false;
        }

        // Ensure .omt extension
        filePath = OMTFormat.ensureExtension(filePath);

        try {
            // Build OMT document structure
            OMTFormat.Document document = buildDocument(layerManager, faceMappings, materials);

            // Encode the archive (native codec, Cenda co_omt_*, OpenMason #3), write it to a temp file
            // beside the target and move it into place, so a failure part-way (e.g. a PNG encode
            // error) leaves the existing project untouched instead of truncated.
            byte[] archive = buildArchive(document, layerManager, materialTextures);
            Path targetPath = Path.of(filePath).toAbsolutePath();
            Path tempFile = Files.createTempFile(targetPath.getParent(), "omt_", ".tmp");
            try {
                Files.write(tempFile, archive);
                Files.move(tempFile, targetPath,
                        StandardCopyOption.REPLACE_EXISTING, StandardCopyOption.ATOMIC_MOVE);
            } catch (IOException | RuntimeException e) {
                Files.deleteIfExists(tempFile);
                throw e;
            }

            logger.info("Saved .OMT file: {} ({} face mappings, {} materials)",
                    filePath, faceMappings.size(), materials.size());
            return true;

        } catch (IOException e) {
            logger.error("Error saving .OMT file: {}", filePath, e);
            return false;
        }
    }

    /**
     * The archive bytes: the manifest, every layer PNG and the material texture PNGs, in that order.
     * The manifest is laid out as the Jackson writer this replaced laid it out, platform line ending included.
     */
    private byte[] buildArchive(OMTFormat.Document document, LayerManager layerManager,
                                Map<Integer, PixelCanvas> materialTextures) throws IOException {
        try (OmtDocument doc = OmtDocument.create()) {
            doc.setVersion(document.version());
            doc.setInfo(new OmtDocument.Info(document.canvasSize().width(), document.canvasSize().height(),
                    document.activeLayerIndex(), "\r\n".equals(System.lineSeparator())));

            List<Layer> layers = layerManager.getLayers();
            List<OmtDocument.Layer> stored = new ArrayList<>(layers.size());
            for (int i = 0; i < layers.size(); i++) {
                Layer layer = layers.get(i);
                byte[] pngData = encodePNG(layer);
                if (pngData == null) {
                    throw new IOException("Failed to encode PNG for layer: " + layer.getName());
                }
                OMTFormat.LayerInfo info = document.layers().get(i);
                stored.add(new OmtDocument.Layer(info.name(), info.dataFile(), pngData, info.opacity(), info.visible()));
            }
            doc.setLayers(stored);

            List<OmtDocument.FaceMapping> mappings = new ArrayList<>(document.faceMappings().size());
            for (OMTFormat.FaceMappingInfo m : document.faceMappings()) {
                mappings.add(new OmtDocument.FaceMapping(m.faceId(), m.materialId(),
                        m.u0(), m.v0(), m.u1(), m.v1(), m.uvRotation()));
            }
            doc.setFaceMappings(mappings);

            List<OmtDocument.Material> materials = new ArrayList<>(document.materials().size());
            for (OMTFormat.MaterialInfo m : document.materials()) {
                materials.add(new OmtDocument.Material(m.materialId(), m.name(), m.renderLayer(), m.textureFile()));
            }
            doc.setMaterials(materials);

            for (OMTFormat.MaterialInfo materialInfo : document.materials()) {
                PixelCanvas texture = materialTextures.get(materialInfo.materialId());
                if (texture == null) {
                    logger.warn("No texture data for material {} ({}), skipping PNG",
                            materialInfo.materialId(), materialInfo.name());
                    continue;
                }
                byte[] pngData = encodeCanvasPNG(texture);
                if (pngData == null) {
                    throw new IOException("Failed to encode PNG for material texture: " + materialInfo.textureFile());
                }
                doc.setEntry(materialInfo.textureFile(), pngData);
            }
            return doc.write();
        } catch (IllegalArgumentException | IllegalStateException e) {
            throw new IOException("Could not build the .OMT archive: " + e.getMessage(), e);
        }
    }

    /**
     * Build OMT document structure from LayerManager and face mapping data.
     *
     * @param layerManager source layer manager
     * @param faceMappings per-face UV mapping entries
     * @param materials    material definition entries
     * @return OMT document
     */
    private OMTFormat.Document buildDocument(LayerManager layerManager,
                                             List<OMTFormat.FaceMappingInfo> faceMappings,
                                             List<OMTFormat.MaterialInfo> materials) {
        // Get canvas dimensions from first layer
        Layer firstLayer = layerManager.getLayer(0);
        int width = firstLayer.getCanvas().getWidth();
        int height = firstLayer.getCanvas().getHeight();
        OMTFormat.CanvasSize canvasSize = new OMTFormat.CanvasSize(width, height);

        // Build layer info list
        List<OMTFormat.LayerInfo> layerInfos = new ArrayList<>();
        List<Layer> layers = layerManager.getLayers();
        for (int i = 0; i < layers.size(); i++) {
            Layer layer = layers.get(i);
            String layerFilename = OMTFormat.generateLayerFilename(i);
            OMTFormat.LayerInfo layerInfo = new OMTFormat.LayerInfo(
                    layer.getName(),
                    layer.isVisible(),
                    layer.getOpacity(),
                    layerFilename
            );
            layerInfos.add(layerInfo);
        }

        // Get active layer index
        int activeLayerIndex = layerManager.getActiveLayerIndex();

        // Build document
        return new OMTFormat.Document(
                OMTFormat.FORMAT_VERSION,
                canvasSize,
                layerInfos,
                activeLayerIndex,
                faceMappings,
                materials
        );
    }

    /**
     * Encode layer pixels to PNG format.
     *
     * @param layer layer to encode
     * @return PNG data as byte array, or null if failed
     */
    private byte[] encodePNG(Layer layer) {
        try {
            // Get pixel data
            int width = layer.getCanvas().getWidth();
            int height = layer.getCanvas().getHeight();
            byte[] pixelBytes = layer.getCanvas().getPixelsAsRGBABytes();

            // Create ByteBuffer for STB
            ByteBuffer buffer = BufferUtils.createByteBuffer(pixelBytes.length);
            buffer.put(pixelBytes);
            buffer.flip();

            // Write PNG to memory using STB
            // Note: STB can write to memory via callback, but for simplicity we'll use temp file
            File tempFile = File.createTempFile("omt_layer_", ".png");
            tempFile.deleteOnExit();

            int stride = width * 4; // 4 bytes per pixel (RGBA)
            boolean success = STBImageWrite.stbi_write_png(
                    tempFile.getAbsolutePath(),
                    width,
                    height,
                    4,
                    buffer,
                    stride
            );

            if (!success) {
                logger.error("STB PNG encoding failed");
                return null;
            }

            // Read PNG data from temp file
            byte[] pngData = readFileToByteArray(tempFile);
            tempFile.delete();

            return pngData;

        } catch (Exception e) {
            logger.error("Error encoding PNG", e);
            return null;
        }
    }

    /**
     * Encode raw RGBA byte data to PNG format.
     * Usable from both the OMT serializer and the OMO serializer for material textures.
     *
     * @param rgbaBytes raw RGBA pixel data
     * @param width     image width in pixels
     * @param height    image height in pixels
     * @return PNG data as byte array, or null if failed
     */
    public static byte[] encodeRGBAToPNG(byte[] rgbaBytes, int width, int height) {
        if (rgbaBytes == null || rgbaBytes.length == 0 || width <= 0 || height <= 0) {
            return null;
        }

        try {
            ByteBuffer buffer = BufferUtils.createByteBuffer(rgbaBytes.length);
            buffer.put(rgbaBytes);
            buffer.flip();

            File tempFile = File.createTempFile("omt_rgba_", ".png");
            tempFile.deleteOnExit();

            int stride = width * 4;
            boolean success = STBImageWrite.stbi_write_png(
                    tempFile.getAbsolutePath(), width, height, 4, buffer, stride);

            if (!success) {
                logger.error("STB PNG encoding failed for {}x{}", width, height);
                return null;
            }

            byte[] pngData = readFileBytes(tempFile);
            tempFile.delete();
            return pngData;

        } catch (Exception e) {
            logger.error("Error encoding RGBA to PNG", e);
            return null;
        }
    }

    /**
     * Read a file into a byte array (static utility for encodeRGBAToPNG).
     */
    private static byte[] readFileBytes(File file) throws IOException {
        try (FileInputStream fis = new FileInputStream(file);
             ByteArrayOutputStream baos = new ByteArrayOutputStream()) {
            byte[] buf = new byte[8192];
            int n;
            while ((n = fis.read(buf)) != -1) {
                baos.write(buf, 0, n);
            }
            return baos.toByteArray();
        }
    }

    /**
     * Encode a PixelCanvas to PNG format.
     *
     * @param canvas pixel canvas to encode
     * @return PNG data as byte array, or null if failed
     */
    private byte[] encodeCanvasPNG(PixelCanvas canvas) {
        return encodeRGBAToPNG(canvas.getPixelsAsRGBABytes(),
                               canvas.getWidth(), canvas.getHeight());
    }

    /**
     * Read file contents to byte array.
     *
     * @param file file to read
     * @return file contents
     * @throws IOException if read fails
     */
    private byte[] readFileToByteArray(File file) throws IOException {
        try (FileInputStream fis = new FileInputStream(file);
             ByteArrayOutputStream baos = new ByteArrayOutputStream()) {

            byte[] buffer = new byte[8192];
            int bytesRead;
            while ((bytesRead = fis.read(buffer)) != -1) {
                baos.write(buffer, 0, bytesRead);
            }

            return baos.toByteArray();
        }
    }

    /**
     * Validate file path for writing.
     *
     * @param filePath file path to validate
     * @return true if path is valid and writable
     */
    public boolean validateFilePath(String filePath) {
        if (filePath == null || filePath.trim().isEmpty()) {
            return false;
        }

        try {
            File file = new File(OMTFormat.ensureExtension(filePath));
            File parent = file.getParentFile();

            // Check if parent directory exists or can be created
            if (parent != null && !parent.exists()) {
                return parent.mkdirs();
            }

            return true;
        } catch (Exception e) {
            logger.warn("Invalid file path: {}", filePath, e);
            return false;
        }
    }
}
