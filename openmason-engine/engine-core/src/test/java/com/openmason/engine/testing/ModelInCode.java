package com.openmason.engine.testing;

import com.fasterxml.jackson.databind.ObjectMapper;
import com.openmason.engine.anim.AnimClipDocument;
import com.openmason.engine.anim.AnimClipDocument.Key;
import com.openmason.engine.entity.model.EntityGeometry;
import com.openmason.engine.entity.model.EntityModelLoader;
import com.openmason.engine.rig.RigClip;
import org.joml.Vector3f;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.UncheckedIOException;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Map;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;
import java.util.zip.ZipOutputStream;

/** A model made in code, as an {@code .omo} like every model; and the clips and fixture models of such tests. */
public final class ModelInCode {

    private final Map<String, Object> manifest = new HashMap<>();
    private final List<Float> vertices = new ArrayList<>();
    private final List<Integer> indices = new ArrayList<>(), faces = new ArrayList<>();
    private final List<Map<String, Object>> parts = new ArrayList<>(), mappings = new ArrayList<>(), materials = new ArrayList<>(),
        sockets = new ArrayList<>(), groups = new ArrayList<>(), morphs = new ArrayList<>(), skins = new ArrayList<>();
    private final List<String> joints = new ArrayList<>();
    private List<List<Object>> weights;
    private int partVertex, partFace, face = -1;

    public ModelInCode part(String id) {
        return part(id, null, new Vector3f());
    }

    /** The next part (its name is its id); what follows belongs to it. */
    public ModelInCode part(String id, String parent, Vector3f origin) {
        partVertex = vertices.size() / 3;
        partFace = face + 1;
        Map<String, Object> part = new HashMap<>(Map.of("id", id, "name", id, "originX", origin.x, "originY", origin.y,
            "originZ", origin.z, "vertexStart", partVertex, "vertexCount", 0, "faceStart", partFace, "faceCount", 0));
        part.put("parentId", parent);
        parts.add(part);
        weights = new ArrayList<>();
        skins.add(Map.of("partId", id, "vertices", weights));
        return this;
    }

    private String part() {
        return (String) parts.getLast().get("id");
    }

    /** One face of {@code triangles} (indices into its own corners) in {@code material}. */
    public ModelInCode face(int material, float[] corners, int... triangles) {
        int first = vertices.size() / 3;
        for (float c : corners) vertices.add(c);
        mappings.add(Map.of("faceId", ++face, "materialId", material, "u1", 1, "v1", 1));
        for (int i = 0; i < triangles.length; i++) {
            indices.add(first + triangles[i]);
            if (i % 3 == 0) faces.add(face);
        }
        parts.getLast().put("vertexCount", vertices.size() / 3 - partVertex);
        parts.getLast().put("faceCount", face + 1 - partFace);
        return this;
    }

    /** An upright square of half size {@code h} about (x, 0, z), facing +Z. */
    public ModelInCode square(int material, float x, float z, float h) {
        return face(material, new float[]{x - h, -h, z, x + h, -h, z, x + h, h, z, x - h, h, z}, 0, 1, 2, 0, 2, 3);
    }

    /** A material of one colour; without one its faces are not lit. */
    public ModelInCode color(int material, float r, float g, float b) {
        materials.add(Map.of("materialId", material, "name", "m" + material, "renderLayer", "OPAQUE", "baseColor", new float[]{r, g, b, 1}));
        return this;
    }

    /** Every vertex of the current part, so far, by equal shares of {@code joints}. */
    public ModelInCode skinnedTo(String... joints) {
        float[] shares = new float[joints.length];
        java.util.Arrays.fill(shares, 1f);
        for (int v = 0; v < vertices.size() / 3 - partVertex; v++) weights(v, joints, shares);
        return this;
    }

    /** One vertex of the current part. */
    public ModelInCode weights(int vertex, String[] joints, float[] shares) {
        List<Object> row = new ArrayList<>(List.of(vertex));
        for (int i = 0; i < joints.length; i++) {
            if (!this.joints.contains(joints[i])) this.joints.add(joints[i]);
            row.add(this.joints.indexOf(joints[i]));
            row.add(shares[i]);
        }
        weights.add(row);
        return this;
    }

    public ModelInCode socket(String name, String part, Vector3f pos) {
        sockets.add(Map.of("id", "socket-" + name, "name", name, "parentPartId", part, "posX", pos.x, "posY", pos.y, "posZ", pos.z));
        return this;
    }

    /** A vertex group of the given vertices of the current part. */
    public ModelInCode group(String name, int... vertices) {
        List<Object> rows = new ArrayList<>();
        for (int v : vertices) rows.add(List.of(v, 1));
        groups.add(Map.of("name", name, "parts", List.of(Map.of("partId", part(), "vertices", rows))));
        return this;
    }

    /** A shape key that moves the given vertices of the current part by three numbers each; {@code normals} may be null. */
    public ModelInCode shapeKey(String name, float min, float max, int[] vertices, float[] deltas, float[] normals) {
        List<Object> rows = new ArrayList<>();
        for (int i = 0; i < vertices.length; i++) {
            List<Object> row = new ArrayList<>(List.of(vertices[i], deltas[i * 3], deltas[i * 3 + 1], deltas[i * 3 + 2]));
            if (normals != null) row.addAll(List.of(normals[i * 3], normals[i * 3 + 1], normals[i * 3 + 2]));
            rows.add(row);
        }
        morphs.add(Map.of("name", name, "defaultWeight", 0, "min", min, "max", max,
            "parts", List.of(Map.of("partId", part(), "deltas", rows))));
        return this;
    }

    /** Octahedral normals, two numbers for each vertex of the model. */
    public ModelInCode normals(short[] octahedral) {
        List<Object> rows = new ArrayList<>();
        for (int v = 0; v < octahedral.length / 2; v++) rows.add(List.of(v, octahedral[v * 2], octahedral[v * 2 + 1]));
        manifest.put("shading", Map.of("customNormals", rows));
        return this;
    }

    public byte[] omo() {
        manifest.putAll(Map.of("version", "1.10", "objectName", "in code", "modelType", "custom", "textureFile", "texture.omt",
            "geometry", Map.of("width", 1, "height", 1, "depth", 1, "position", Map.of("x", 0, "y", 0, "z", 0)),
            "mesh", Map.of("vertices", vertices, "texCoords", new float[vertices.size() / 3 * 2], "indices", indices,
                "triangleToFaceId", faces),
            "faceTextures", Map.of("mappings", mappings, "materials", materials), "parts", parts, "attachmentPoints", sockets));
        if (!joints.isEmpty()) manifest.put("skin", Map.of("joints", joints, "parts", skins));
        if (!groups.isEmpty()) manifest.put("vertexGroups", groups);
        if (!morphs.isEmpty()) manifest.put("morphs", morphs);
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        try (ZipOutputStream zip = new ZipOutputStream(out)) {
            zip.putNextEntry(new ZipEntry("manifest.json"));
            zip.write(new ObjectMapper().writeValueAsBytes(manifest));
        } catch (IOException e) {
            throw new UncheckedIOException(e);
        }
        return out.toByteArray();
    }

    public EntityGeometry load() {
        try {
            return EntityModelLoader.geometry(omo());
        } catch (IOException e) {
            throw new UncheckedIOException(e);
        }
    }

    // ---- clips ----

    /** A clip of {@code duration} seconds without a track yet. */
    public static AnimClipDocument clip(float duration, boolean loop) {
        AnimClipDocument doc = AnimClipDocument.create();
        doc.setName("clip");
        doc.setHeader(new AnimClipDocument.Header(30f, duration, loop, false, 0f, 0f, 0));
        return doc;
    }

    /** A clip that holds {@code joint} in one pose. */
    public static RigClip pose(String joint, Vector3f pos, Vector3f rotDeg) {
        AnimClipDocument doc = clip(1f, true);
        Key key = new Key(0f, pos, rotDeg, new Vector3f(1));
        doc.setTrack(new AnimClipDocument.Track(joint, joint, null, false, List.of(key)));
        return RigClip.of(doc);
    }

    // ---- fixtures ----

    /** The first entry of an archive (an SBE) whose name ends with {@code name}, or null. */
    public static byte[] entry(Path archive, String name) throws IOException {
        try (ZipInputStream in = new ZipInputStream(Files.newInputStream(archive))) {
            for (ZipEntry e; (e = in.getNextEntry()) != null; ) {
                if (e.getName().endsWith(name)) return in.readAllBytes();
            }
        }
        return null;
    }

    /** The base model of an SBE. */
    public static EntityGeometry model(Path sbe) throws IOException {
        return EntityModelLoader.geometry(entry(sbe, "model.omo"));
    }
}
