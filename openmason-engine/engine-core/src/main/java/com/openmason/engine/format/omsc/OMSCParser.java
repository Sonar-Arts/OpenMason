package com.openmason.engine.format.omsc;

import com.fasterxml.jackson.databind.JsonNode;
import com.fasterxml.jackson.databind.ObjectMapper;
import com.openmason.engine.format.omo.OMOFormat;
import com.openmason.engine.format.omo.OMOReader;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.io.ByteArrayInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

/**
 * Reads {@code .omsc} archives, through the native codec ({@link NativeScene}): that fills in what is missing, checks what the
 * instances refer to and never looks at the version. Here its manifest only becomes records.
 */
public class OMSCParser {

    private static final Logger logger = LoggerFactory.getLogger(OMSCParser.class);

    private final ObjectMapper objectMapper = new ObjectMapper();

    /** Manifest plus raw bytes, without decoding the embedded models. */
    public record RawParse(OMSCFormat.Document manifest, Map<String, byte[]> modelBytesById) {
    }

    /** Parse and decode every embedded OMO. */
    public OMSCParseResult parse(Path omscPath) throws IOException {
        RawParse raw = parseRaw(omscPath);

        Map<String, OMOReader.ReadResult> decoded = new LinkedHashMap<>();
        OMOReader reader = new OMOReader();
        for (Map.Entry<String, byte[]> entry : raw.modelBytesById().entrySet()) {
            try (InputStream in = new ByteArrayInputStream(entry.getValue())) {
                decoded.put(entry.getKey(), reader.read(in));
            } catch (Exception e) {
                // A model that will not decode should not sink the whole scene; the host
                // renders a placeholder for it.
                logger.warn("Embedded model '{}' failed to decode: {}", entry.getKey(), e.getMessage());
            }
        }
        return new OMSCParseResult(raw.manifest(), raw.modelBytesById(), decoded);
    }

    /**
     * Parse the manifest and collect embedded bytes without decoding them — enough for
     * re-export or inspection.
     */
    public RawParse parseRaw(Path omscPath) throws IOException {
        try (NativeScene scene = NativeScene.read(Files.readAllBytes(omscPath))) {
            for (String warning : scene.warnings()) {
                logger.warn("{}: {}", omscPath, warning);
            }
            OMSCFormat.Document manifest = parseManifest(scene.manifest());
            Map<String, byte[]> byModelId = new LinkedHashMap<>();
            for (OMSCFormat.ModelRef ref : manifest.models()) {
                byte[] data = scene.model(ref.modelId());
                if (data != null) byModelId.put(ref.modelId(), data);
            }
            return new RawParse(manifest, byModelId);
        }
    }

    private OMSCFormat.Document parseManifest(String json) throws IOException {
        JsonNode root = objectMapper.readTree(json);

        List<OMSCFormat.ModelRef> models = new ArrayList<>();
        JsonNode modelsNode = root.get("models");
        if (modelsNode != null && modelsNode.isArray()) {
            for (JsonNode node : modelsNode) {
                models.add(new OMSCFormat.ModelRef(
                        text(node, "modelId", null),
                        text(node, "path", null),
                        text(node, "sourceName", null),
                        text(node, "file", null),
                        text(node, "checksum", ""),
                        node.has("size") ? node.get("size").asLong() : 0L));
            }
        }

        List<OMSCFormat.InstanceEntry> instances = new ArrayList<>();
        JsonNode instancesNode = root.get("instances");
        if (instancesNode != null && instancesNode.isArray()) {
            for (JsonNode node : instancesNode) {
                instances.add(new OMSCFormat.InstanceEntry(
                        text(node, "id", null),
                        text(node, "name", "Instance"),
                        text(node, "modelId", null),
                        parseTransform(node.get("transform")),
                        !node.has("visible") || node.get("visible").asBoolean(),
                        node.has("locked") && node.get("locked").asBoolean()));
            }
        }

        return new OMSCFormat.Document(
                text(root, "version", OMSCFormat.FORMAT_VERSION),
                text(root, "sceneName", "Untitled Scene"),
                text(root, "author", null),
                text(root, "description", null),
                text(root, "createdAt", null),
                text(root, "lastSavedAt", null),
                models, instances,
                parseCamera(root.get("camera")),
                parseViewport(root.get("viewport")));
    }

    private static OMOFormat.ModelTransform parseTransform(JsonNode node) {
        if (node == null || node.isNull()) {
            return OMOFormat.ModelTransform.identity();
        }
        return new OMOFormat.ModelTransform(
                f(node, "posX", 0), f(node, "posY", 0), f(node, "posZ", 0),
                f(node, "rotX", 0), f(node, "rotY", 0), f(node, "rotZ", 0),
                f(node, "scaleX", 1), f(node, "scaleY", 1), f(node, "scaleZ", 1));
    }

    private static OMSCFormat.CameraState parseCamera(JsonNode node) {
        if (node == null || node.isNull()) {
            return null;
        }
        return new OMSCFormat.CameraState(
                text(node, "mode", "ARCBALL"),
                f(node, "distance", 10), f(node, "pitch", 20), f(node, "yaw", 45), f(node, "fov", 45),
                f(node, "targetX", 0), f(node, "targetY", 0), f(node, "targetZ", 0));
    }

    private static OMSCFormat.ViewportState parseViewport(JsonNode node) {
        if (node == null || node.isNull()) {
            return null;
        }
        return new OMSCFormat.ViewportState(
                i(node, "viewModeIndex", 0),
                i(node, "renderModeIndex", 0),
                b(node, "gridVisible", true),
                b(node, "axesVisible", true),
                b(node, "unrenderedMode", false),
                b(node, "showVertices", false),
                b(node, "showGizmo", true),
                b(node, "gridSnappingEnabled", false),
                f(node, "gridSnappingIncrement", 0.25f));
    }

    private static String text(JsonNode node, String field, String fallback) {
        JsonNode value = node.get(field);
        return value == null || value.isNull() ? fallback : value.asText();
    }

    private static float f(JsonNode node, String field, float fallback) {
        JsonNode value = node.get(field);
        return value == null || value.isNull() ? fallback : (float) value.asDouble();
    }

    private static int i(JsonNode node, String field, int fallback) {
        JsonNode value = node.get(field);
        return value == null || value.isNull() ? fallback : value.asInt();
    }

    private static boolean b(JsonNode node, String field, boolean fallback) {
        JsonNode value = node.get(field);
        return value == null || value.isNull() ? fallback : value.asBoolean();
    }
}
