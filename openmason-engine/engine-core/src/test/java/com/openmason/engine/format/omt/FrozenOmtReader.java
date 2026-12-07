package com.openmason.engine.format.omt;

import com.fasterxml.jackson.databind.DeserializationFeature;
import com.fasterxml.jackson.databind.ObjectMapper;

import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Map;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

/**
 * FROZEN copy of the Java {@code .omt} reader (Jackson DTOs over a zip stream) as it was before OpenMason #3 moved
 * {@link OMTReader} onto the native codec. The parity oracle of {@link OmtNativeParityTest}; never change its parsing
 * to make a test pass.
 */
public final class FrozenOmtReader {

    private static final String MANIFEST_FILENAME = "manifest.json";
    private static final String LAYER_PREFIX = "layer_";
    private static final String LAYER_SUFFIX = ".png";

    private final ObjectMapper objectMapper;

    public FrozenOmtReader() {
        this.objectMapper = new ObjectMapper();
        this.objectMapper.configure(DeserializationFeature.FAIL_ON_UNKNOWN_PROPERTIES, false);
    }

    /**
     * Read an OMT archive from raw ZIP bytes.
     */
    public OMTArchive read(byte[] omtBytes) throws IOException {
        if (omtBytes == null || omtBytes.length == 0) {
            throw new IOException("OMT data is empty");
        }
        try (InputStream in = new ByteArrayInputStream(omtBytes)) {
            return read(in);
        }
    }

    /**
     * Read an OMT archive from an arbitrary input stream.
     * Caller owns the stream — this method does not close it.
     */
    public OMTArchive read(InputStream in) throws IOException {
        byte[] manifestData = null;
        Map<String, byte[]> layerData = new HashMap<>();

        try (ZipInputStream zis = new ZipInputStream(in)) {
            ZipEntry entry;
            while ((entry = zis.getNextEntry()) != null) {
                String name = entry.getName();
                byte[] data = readEntry(zis);
                if (MANIFEST_FILENAME.equals(name)) {
                    manifestData = data;
                } else if (name.startsWith(LAYER_PREFIX) && name.endsWith(LAYER_SUFFIX)) {
                    layerData.put(name, data);
                }
                // material_*.png and unknown entries are ignored — UI textures
                // only need composited layer pixels.
                zis.closeEntry();
            }
        }

        if (manifestData == null) {
            throw new IOException("OMT archive is missing manifest.json");
        }

        ManifestDTO manifest = objectMapper.readValue(manifestData, ManifestDTO.class);
        if (manifest.canvasSize == null) {
            throw new IOException("OMT manifest is missing canvasSize");
        }
        if (manifest.layers == null || manifest.layers.isEmpty()) {
            throw new IOException("OMT manifest contains no layers");
        }

        OMTArchive.CanvasSize canvas = new OMTArchive.CanvasSize(
                manifest.canvasSize.width, manifest.canvasSize.height);

        List<OMTArchive.Layer> layers = new ArrayList<>(manifest.layers.size());
        for (LayerDTO dto : manifest.layers) {
            byte[] png = layerData.get(dto.dataFile);
            if (png == null) {
                throw new IOException("OMT layer PNG missing from archive: " + dto.dataFile);
            }
            layers.add(new OMTArchive.Layer(dto.name, dto.visible, dto.opacity, png));
        }

        int activeIndex = clampActive(manifest.activeLayerIndex, layers.size());
        return new OMTArchive(canvas, layers, activeIndex);
    }

    private static int clampActive(int requested, int layerCount) {
        if (requested < 0) return 0;
        if (requested >= layerCount) return layerCount - 1;
        return requested;
    }

    private static byte[] readEntry(ZipInputStream zis) throws IOException {
        ByteArrayOutputStream baos = new ByteArrayOutputStream();
        byte[] buf = new byte[8192];
        int read;
        while ((read = zis.read(buf)) != -1) {
            baos.write(buf, 0, read);
        }
        return baos.toByteArray();
    }

    private static class ManifestDTO {
        public String version;
        public CanvasDTO canvasSize;
        public List<LayerDTO> layers;
        public int activeLayerIndex;
    }

    private static class CanvasDTO {
        public int width;
        public int height;
    }

    private static class LayerDTO {
        public String name;
        public boolean visible;
        public float opacity;
        public String dataFile;
    }
}
