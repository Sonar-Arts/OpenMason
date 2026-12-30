package com.openmason.engine.entity.model;

import com.openmason.engine.format.mesh.ParsedFaceMapping;
import com.openmason.engine.format.mesh.ParsedMaterialData;
import com.openmason.engine.format.mesh.ParsedMeshData;
import com.openmason.engine.format.omo.OMOFormat;
import com.openmason.engine.format.omo.OMOReader;
import com.openmason.engine.rig.RigJoint;
import com.openmason.engine.rig.RigModel;
import com.openmason.engine.rig.RigMorphs;
import com.openmason.engine.rig.Skin;
import org.joml.Vector3f;

import javax.imageio.ImageIO;
import java.awt.image.BufferedImage;
import java.io.ByteArrayInputStream;
import java.io.IOException;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;
import java.util.Map;
import java.util.Objects;
import java.util.Set;

/**
 * {@link EntityModelLoader#buildGeometry} as it was in Java, before the native loader took over (OpenMason #196).
 * What {@link EntityModelLoaderParityTest} holds the native one to: never edit.
 */
final class FrozenEntityModelLoader {

    private FrozenEntityModelLoader() {
    }

    /**
     * Build render-ready geometry from an already-parsed OMO. Public so
     * callers with a {@link OMOReader.ReadResult} in hand (e.g. the
     * animated-block renderer, which gets per-state OMOs from a block model)
     * can reuse the exact mob geometry pipeline.
     */
    public static EntityGeometry buildGeometry(OMOReader.ReadResult omo) throws IOException {
        ParsedMeshData mesh = omo.meshData();
        if (mesh == null || !mesh.hasGeometry()) {
            throw new IOException("OMO model has no mesh geometry");
        }

        // faceId -> materialId
        Map<Integer, Integer> faceMaterial = new HashMap<>();
        for (ParsedFaceMapping mapping : omo.faceMappings()) {
            faceMaterial.put(mapping.faceId(), mapping.materialId());
        }

        // faceId -> [indexStart, indexCount] from the triangle->face map
        Map<Integer, int[]> faceIndexRange = buildFaceIndexRanges(mesh.triangleToFaceId());

        // Parts
        List<EntityPart> parts = new ArrayList<>();
        for (OMOFormat.PartEntry pe : omo.parts()) {
            List<EntityFace> faces = new ArrayList<>();
            for (int faceId = pe.faceStart(); faceId < pe.faceStart() + pe.faceCount(); faceId++) {
                int[] range = faceIndexRange.get(faceId);
                if (range == null) continue;
                int materialId = faceMaterial.getOrDefault(faceId, -1);
                faces.add(new EntityFace(faceId, materialId, range[0], range[1]));
            }
            EntityPart part = new EntityPart(
                    pe.id(), pe.name(), pe.parentId(),
                    new Vector3f(pe.originX(), pe.originY(), pe.originZ()),
                    new Vector3f(pe.posX(), pe.posY(), pe.posZ()),
                    new Vector3f(pe.rotX(), pe.rotY(), pe.rotZ()),
                    new Vector3f(pe.scaleX(), pe.scaleY(), pe.scaleZ()),
                    faces, pe.visible());
            parts.add(part);
        }

        // Partless OMOs (single-cube block models don't persist a parts array):
        // synthesize one identity-rest part covering every face, named after
        // the model so clips authored in the tool still bind — the tool's
        // per-session part UUIDs aren't stable, but clip tracks carry the part
        // NAME as a hint and the renderer falls back to name matching.
        if (parts.isEmpty()) {
            List<EntityFace> allFaces = new ArrayList<>();
            for (Map.Entry<Integer, int[]> e : faceIndexRange.entrySet()) {
                int faceId = e.getKey();
                int[] range = e.getValue();
                allFaces.add(new EntityFace(faceId, faceMaterial.getOrDefault(faceId, -1),
                        range[0], range[1]));
            }
            String name = omo.document() != null && omo.document().objectName() != null
                    ? omo.document().objectName() : "root";
            parts.add(new EntityPart(
                    "synthetic:root", name, null,
                    new Vector3f(0, 0, 0),   // pivot at the model origin
                    new Vector3f(0, 0, 0),
                    new Vector3f(0, 0, 0),
                    new Vector3f(1, 1, 1),
                    allFaces));
        }

        // Saved editor documents retain orphaned materials. Avoid decoding
        // their PNGs and retaining pixel arrays the renderer will never use.
        Set<Integer> usedMaterials = new HashSet<>();
        for (EntityPart part : parts) {
            for (EntityFace face : part.faces()) {
                if (face.indexCount() > 0) usedMaterials.add(face.materialId());
            }
        }
        // OMO 1.9 base colour multiplies the image; a colour-only material draws a 1x1 white image times it.
        Map<Integer, MaterialImage> materials = new HashMap<>();
        for (ParsedMaterialData material : omo.materials()) {
            if (!usedMaterials.contains(material.materialId())) continue;
            if (material.texturePng() != null) {
                MaterialImage image = decodePng(material.texturePng());
                materials.put(material.materialId(), material.baseColor() == null ? image
                        : new MaterialImage(image.width(), image.height(), image.rgba(), material.baseColor()));
            } else if (material.baseColor() != null) {
                materials.put(material.materialId(), MaterialImage.solid(material.baseColor()));
            }
        }

        // Mesh and UVs are used exactly as authored in the OMO — no remapping.
        // Guard against null arrays (e.g. models with no UV data) to prevent NPE in uploadVariant.
        float[] vertices  = mesh.vertices()  != null ? mesh.vertices()  : new float[0];
        float[] texCoords = mesh.texCoords() != null ? mesh.texCoords() : new float[0];
        int[]   indices   = mesh.indices()   != null ? mesh.indices()   : new int[0];

        // Corner normals (OMO 1.9 shading, OpenMason #169), once per model, over the mesh as authored (parts shade
        // apart, like separate Blender objects). Null = every corner flat: no shading section (OMO 1.9: absent =
        // flat, so every older asset keeps its exact look) or nothing smooth in it.
        short[] normals = cornerNormals(omo.shading(), parts, vertices, indices, mesh.triangleToFaceId());

        // A vertex is bound to ONE joint; a vertex two parts both index (none of the shipped models
        // has one) is duplicated so each part keeps moving its own copy, as the per-part draw did.
        // Per-vertex data (normals) follows the copies.
        int authoredVertexCount = vertices.length / 3;
        SplitMesh split = splitSharedVertices(parts, vertices, texCoords, indices, normals);
        vertices = split.vertices();
        texCoords = split.texCoords();
        indices = split.indices();
        normals = split.normals();

        // Attachment points (OMO v1.7+)
        List<EntityAttachmentPoint> attachmentPoints = new ArrayList<>();
        for (OMOFormat.AttachmentPointEntry ap : omo.attachmentPoints()) {
            attachmentPoints.add(new EntityAttachmentPoint(
                    ap.id(), ap.name(), ap.parentPartId(), ap.parentPartName(),
                    new Vector3f(ap.posX(), ap.posY(), ap.posZ()),
                    new Vector3f(ap.rotX(), ap.rotY(), ap.rotZ()),
                    new Vector3f(ap.scaleX(), ap.scaleY(), ap.scaleZ())));
        }

        // The rig: parts (joint i = part i), then the skeleton, plus skin weights (OMO 1.8).
        int[] partJointOfVertex = EntityGeometry.partJointOfVertex(parts, indices, vertices);
        int[] partVertexStart = new int[parts.size()];
        for (int i = 0; i < parts.size() && i < omo.parts().size(); i++) {
            partVertexStart[i] = omo.parts().get(i).vertexStart();
        }
        // Morph targets (OMO 1.9 shape keys, OpenMason #171): part-local rows over the authored soup, then through
        // the same split as every other per-vertex array (a copy takes its source's rows); they become the rig's
        // morph channels when its native rig is built, before anything poses it.
        com.openmason.engine.rig.RigMorphs morphs = morphTargets(omo, authoredVertexCount, split.source(),
                vertices.length / 3);
        RigModel rig = buildRig(EntityGeometry.partSpecs(parts), omo.bones(), omo.skin(),
                partVertexStart, partJointOfVertex, morphs);

        // Vertex groups (OMO 1.9, OpenMason #172): the mask plan over the split mesh, keyed by draw batch; its
        // reordered index buffer replaces the authored one (triangles stay inside their batch, faces keep their
        // ranges). No groups: the indices are exactly as authored.
        com.openmason.engine.format.omo.MaskPlan maskPlan = maskPlan(omo, parts, indices, vertices.length / 3,
                split.source(), authoredVertexCount);
        if (maskPlan != null) indices = maskPlan.indices();

        return new EntityGeometry(vertices, texCoords, indices, parts, materials,
                computeRestMinY(vertices, indices), attachmentPoints, rig, normals, maskPlan);
    }

    /** Soup range of each authored part (vertexStart, vertexCount) by part id, in {@code omo.parts()} order. */
    private static List<String> partIdsOf(OMOReader.ReadResult omo) {
        List<String> ids = new ArrayList<>(omo.parts().size());
        for (OMOFormat.PartEntry pe : omo.parts()) ids.add(pe.id());
        return ids;
    }

    /**
     * The model's morph targets over its (split) soup, or null when it has none. Package-visible for tests.
     */
    static com.openmason.engine.rig.RigMorphs morphTargets(OMOReader.ReadResult omo, int authoredVertexCount,
                                                           int[] source, int vertexCount) {
        if (omo.morphs().isEmpty() || omo.parts().isEmpty()) return null;
        int[] first = new int[omo.parts().size()];
        int[] count = new int[omo.parts().size()];
        for (int p = 0; p < first.length; p++) {
            first[p] = omo.parts().get(p).vertexStart();
            count[p] = omo.parts().get(p).vertexCount();
        }
        com.openmason.engine.rig.RigMorphs authored = com.openmason.engine.rig.RigMorphs.fromParts(omo.morphs(),
                partIdsOf(omo), first, count, authoredVertexCount);
        if (authored == null || authored.targetCount() == 0) {
            if (authored != null) authored.close();
            return null;
        }
        if (source == null) return authored;
        try (authored) {
            return authored.remap(vertexCount, source);
        }
    }

    /**
     * The vertex-group mask plan over the (split) soup, or null without groups. Group rows are part-local
     * ({@code soup = vertexStart + local}); a split copy belongs to every group its source does. Triangle key = its
     * (part, material) draw batch, so {@code ModelDrawPlan} / host plans built from the faces stay valid on the
     * reordered buffer; triangles no face draws get key -1.
     */
    static com.openmason.engine.format.omo.MaskPlan maskPlan(OMOReader.ReadResult omo, List<EntityPart> parts,
                                                             int[] indices, int vertexCount, int[] source,
                                                             int authoredVertexCount) {
        if (omo.vertexGroups().isEmpty() || indices.length == 0) return null;
        Map<String, Integer> partIndex = new HashMap<>();
        for (int p = 0; p < omo.parts().size(); p++) partIndex.putIfAbsent(omo.parts().get(p).id(), p);
        // Split copies of each authored vertex.
        int[] copyHead = null, copyNext = null;
        if (source != null) {
            copyHead = new int[authoredVertexCount];
            java.util.Arrays.fill(copyHead, -1);
            copyNext = new int[vertexCount];
            for (int v = vertexCount - 1; v >= authoredVertexCount; v--) {
                copyNext[v] = copyHead[source[v]];
                copyHead[source[v]] = v;
            }
        }
        List<String> names = new ArrayList<>(omo.vertexGroups().size());
        int[] groupRows = new int[omo.vertexGroups().size() + 1];
        int[] rowVertices = new int[64];
        float[] rowWeights = new float[64];
        int rows = 0;
        for (int g = 0; g < omo.vertexGroups().size(); g++) {
            OMOFormat.VertexGroupData group = omo.vertexGroups().get(g);
            names.add(group.name());
            for (OMOFormat.GroupPart gp : group.parts()) {
                Integer p = partIndex.get(gp.partId());
                if (p == null) continue;
                OMOFormat.PartEntry pe = omo.parts().get(p);
                int[] local = gp.vertices();
                float[] w = gp.weights();
                for (int r = 0; r < local.length; r++) {
                    if (local[r] < 0 || local[r] >= pe.vertexCount()) continue;
                    int v = pe.vertexStart() + local[r];
                    if (v < 0 || v >= authoredVertexCount) continue;
                    for (int c = v; c >= 0; c = (c == v ? (copyHead == null ? -1 : copyHead[v]) : copyNext[c])) {
                        if (rows == rowVertices.length) {
                            rowVertices = java.util.Arrays.copyOf(rowVertices, rows * 2);
                            rowWeights = java.util.Arrays.copyOf(rowWeights, rows * 2);
                        }
                        rowVertices[rows] = c;
                        rowWeights[rows++] = w[r];
                    }
                }
            }
            groupRows[g + 1] = rows;
        }
        int triangles = indices.length / 3;
        int[] keys = new int[triangles];
        java.util.Arrays.fill(keys, -1);
        Map<Long, Integer> batchKey = new HashMap<>();
        for (int p = 0; p < parts.size(); p++) {
            for (EntityFace f : parts.get(p).faces()) {
                int key = batchKey.computeIfAbsent(((long) p << 32) | (f.materialId() & 0xFFFFFFFFL),
                        k -> batchKey.size());
                int end = Math.min(triangles, (f.indexStart() + f.indexCount()) / 3);
                for (int t = Math.max(0, f.indexStart() / 3); t < end; t++) keys[t] = key;
            }
        }
        return com.openmason.engine.format.omo.MaskPlan.create(indices, vertexCount, keys, names, groupRows,
                java.util.Arrays.copyOf(rowVertices, rows), java.util.Arrays.copyOf(rowWeights, rows));
    }

    /**
     * The model's corner normals as {@link EntityGeometry#normals()}: {@code co_mesh_normals} over the authored soup
     * (triangles grouped by the part whose faces draw them), with every corner of a FLAT face (and no custom normal)
     * marked {@code (-32768, -32768)} so the renderer lights it with the drawn face's exact normal. A soup vertex's
     * face is the face of its lowest triangle (the native rule). Null when nothing is smooth.
     */
    static short[] cornerNormals(OMOFormat.ShadingData shading, List<EntityPart> parts, float[] vertices,
                                 int[] indices, int[] triangleToFaceId) {
        if (shading == null) return null;
        int[] smoothWords = shading.smoothWords();
        int[] customVertices = shading.customNormalVertices();
        boolean anySmooth = false;
        for (int w : smoothWords) anySmooth |= w != 0;
        if (!anySmooth && customVertices.length == 0) return null;
        int vertexCount = vertices.length / 3;
        int triangles = indices.length / 3;
        int[] faceIds = triangleToFaceId != null && triangleToFaceId.length >= triangles ? triangleToFaceId : null;

        int[] groups = new int[triangles];
        java.util.Arrays.fill(groups, parts.size());
        for (int p = 0; p < parts.size(); p++) {
            for (EntityFace f : parts.get(p).faces()) {
                int end = Math.min(triangles, (f.indexStart() + f.indexCount()) / 3);
                for (int t = Math.max(0, f.indexStart() / 3); t < end; t++) groups[t] = p;
            }
        }
        Float autoSmooth = shading.autoSmoothAngle();
        short[] oct = com.openmason.engine.format.omo.CendaNormals.meshNormals(vertices, indices, faceIds, groups,
                smoothWords, shading.sharpEdges(), autoSmooth == null ? 0f : autoSmooth, customVertices,
                shading.customNormalOct(), 0f).oct();

        int[] faceOf = new int[vertexCount];
        java.util.Arrays.fill(faceOf, -1);
        for (int t = 0; t < triangles; t++) {
            int face = faceIds != null ? faceIds[t] : t;
            for (int k = 0; k < 3; k++) {
                int v = indices[t * 3 + k];
                if (v >= 0 && v < vertexCount && faceOf[v] < 0) faceOf[v] = face;
            }
        }
        boolean[] custom = new boolean[vertexCount];
        for (int v : customVertices) if (v >= 0 && v < vertexCount) custom[v] = true;
        for (int v = 0; v < vertexCount; v++) {
            int f = faceOf[v];
            boolean smooth = f >= 0 && (f >> 5) < smoothWords.length && ((smoothWords[f >> 5] >>> (f & 31)) & 1) != 0;
            if (!smooth && !custom[v]) {
                oct[v * 2] = Short.MIN_VALUE;
                oct[v * 2 + 1] = Short.MIN_VALUE;
            }
        }
        return oct;
    }

    /** {@code source[v]} = the authored vertex new vertex v copies (null = nothing was split: identity). */
    private record SplitMesh(float[] vertices, float[] texCoords, int[] indices, short[] normals, int[] source) {}

    /**
     * Duplicates every vertex indexed by more than one part's faces (appended; indices rewritten). Per-vertex
     * arrays riding the vertices (normals; morph rows via cr_morphs_remap, vertex-group rows: see maskPlan) copy their
     * source vertex's entry to the duplicate.
     */
    private static SplitMesh splitSharedVertices(List<EntityPart> parts, float[] vertices, float[] texCoords,
                                                 int[] indices, short[] normals) {
        int vertexCount = vertices.length / 3;
        int[] owner = new int[vertexCount];
        java.util.Arrays.fill(owner, -1);
        int[] rewritten = null;
        List<Integer> extraSources = new ArrayList<>();
        Map<Long, Integer> copies = new HashMap<>();
        for (int p = 0; p < parts.size(); p++) {
            for (EntityFace f : parts.get(p).faces()) {
                int end = Math.min(indices.length, f.indexStart() + f.indexCount());
                for (int i = Math.max(0, f.indexStart()); i < end; i++) {
                    int v = indices[i];
                    if (v < 0 || v >= vertexCount) continue;
                    if (owner[v] < 0) {
                        owner[v] = p;
                    } else if (owner[v] != p) {
                        if (rewritten == null) rewritten = indices.clone();
                        long key = ((long) v << 32) | p;
                        Integer copy = copies.get(key);
                        if (copy == null) {
                            copy = vertexCount + extraSources.size();
                            extraSources.add(v);
                            copies.put(key, copy);
                        }
                        rewritten[i] = copy;
                    }
                }
            }
        }
        if (rewritten == null) return new SplitMesh(vertices, texCoords, indices, normals, null);
        int total = vertexCount + extraSources.size();
        float[] v2 = java.util.Arrays.copyOf(vertices, total * 3);
        boolean hasUv = texCoords.length >= vertexCount * 2;
        float[] t2 = hasUv ? java.util.Arrays.copyOf(texCoords, total * 2) : texCoords;
        short[] n2 = normals == null ? null : java.util.Arrays.copyOf(normals, total * 2);
        int[] source = new int[total];
        for (int v = 0; v < vertexCount; v++) source[v] = v;
        for (int k = 0; k < extraSources.size(); k++) {
            int src = extraSources.get(k);
            int dst = vertexCount + k;
            source[dst] = src;
            System.arraycopy(vertices, src * 3, v2, dst * 3, 3);
            if (hasUv) System.arraycopy(texCoords, src * 2, t2, dst * 2, 2);
            if (n2 != null) System.arraycopy(normals, src * 2, n2, dst * 2, 2);
        }
        return new SplitMesh(v2, t2, rewritten, n2, source);
    }

    /**
     * Lowest model-space Y across all rendered (indexed) vertices. Vertices are
     * stored in rest pose, so this is the resting height of the model's feet
     * relative to its origin — the value renderers use to ground-anchor mobs.
     */
    private static float computeRestMinY(float[] vertices, int[] indices) {
        float min = Float.POSITIVE_INFINITY;
        for (int index : indices) {
            float y = vertices[index * 3 + 1];
            if (y < min) {
                min = y;
            }
        }
        return min == Float.POSITIVE_INFINITY ? 0f : min;
    }

    /**
     * Group triangles by face id into contiguous index ranges. {@code value[0]}
     * is the first index, {@code value[1]} the index count.
     */
    private static Map<Integer, int[]> buildFaceIndexRanges(int[] triangleToFaceId) {
        Map<Integer, int[]> ranges = new HashMap<>();
        if (triangleToFaceId == null) return ranges;
        for (int triangle = 0; triangle < triangleToFaceId.length; triangle++) {
            int faceId = triangleToFaceId[triangle];
            int[] range = ranges.get(faceId);
            if (range == null) {
                ranges.put(faceId, new int[]{triangle * 3, 3});
            } else {
                range[1] += 3;
            }
        }
        return ranges;
    }

    /**
     * Decode a PNG into a tightly-packed RGBA8 buffer, rows in source order
     * (top row first) — the texture is uploaded exactly as authored and the
     * OMO's texture coordinates are used verbatim.
     */
    private static MaterialImage decodePng(byte[] png) throws IOException {
        BufferedImage image = ImageIO.read(new ByteArrayInputStream(png));
        if (image == null) {
            throw new IOException("Unsupported material PNG data");
        }
        int w = image.getWidth();
        int h = image.getHeight();
        byte[] rgba = new byte[w * h * 4];
        int[] row = new int[w];
        for (int y = 0; y < h; y++) {
            image.getRGB(0, y, w, 1, row, 0, w);
            int base = y * w * 4;
            for (int x = 0; x < w; x++) {
                int argb = row[x];
                int o = base + x * 4;
                rgba[o]     = (byte) ((argb >> 16) & 0xFF); // R
                rgba[o + 1] = (byte) ((argb >> 8) & 0xFF);  // G
                rgba[o + 2] = (byte) (argb & 0xFF);         // B
                rgba[o + 3] = (byte) ((argb >> 24) & 0xFF); // A
            }
        }
        return new MaterialImage(w, h, rgba);
    }

    // RigModel.build as it was, with its skin.
    private static RigModel buildRig(List<RigModel.PartSpec> parts, List<OMOFormat.BoneEntry> bones, OMOFormat.SkinData skin,
                                 int[] partVertexStart, int[] partJointOfVertex, RigMorphs morphs) {
        Objects.requireNonNull(parts, "parts");
        List<OMOFormat.BoneEntry> boneList = bones == null ? List.of() : bones;
        int vertexCount = partJointOfVertex == null ? 0 : partJointOfVertex.length;

        Map<String, Integer> partIndex = new HashMap<>();
        for (int i = 0; i < parts.size(); i++) {
            if (parts.get(i).id() != null) partIndex.putIfAbsent(parts.get(i).id(), i);
        }
        Map<String, Integer> boneIndex = new HashMap<>();
        for (int b = 0; b < boneList.size(); b++) {
            boneIndex.putIfAbsent(boneList.get(b).id(), parts.size() + b);
        }

        // Which joints skin weights use (they count as moving geometry for head tracking).
        boolean[] skinned = new boolean[parts.size() + boneList.size()];
        List<Skin.Influence> influences = new ArrayList<>();
        if (skin != null && !skin.isEmpty()) {
            int[] jointOfSkinJoint = new int[skin.jointIds().size()];
            for (int k = 0; k < jointOfSkinJoint.length; k++) {
                String id = skin.jointIds().get(k);
                Integer j = partIndex.containsKey(id) ? partIndex.get(id) : boneIndex.get(id);
                jointOfSkinJoint[k] = j == null ? -1 : j;
            }
            for (OMOFormat.PartSkin ps : skin.parts()) {
                Integer p = partIndex.get(ps.partId());
                if (p == null || partVertexStart == null || p >= partVertexStart.length) continue;
                int start = partVertexStart[p];
                for (OMOFormat.SkinVertex sv : ps.vertices()) {
                    int v = start + sv.localVertex();
                    if (sv.localVertex() < 0 || v < 0 || v >= vertexCount) continue;
                    List<Integer> js = new ArrayList<>();
                    List<Float> ws = new ArrayList<>();
                    for (int k = 0; k < sv.joints().length; k++) {
                        int j = jointOfSkinJoint[sv.joints()[k]];
                        if (j < 0) continue;
                        js.add(j);
                        ws.add(sv.weights()[k]);
                        skinned[j] = true;
                    }
                    if (js.isEmpty()) continue;
                    int[] ja = js.stream().mapToInt(Integer::intValue).toArray();
                    float[] wa = new float[ws.size()];
                    for (int k = 0; k < wa.length; k++) wa[k] = ws.get(k);
                    influences.add(new Skin.Influence(v, ja, wa));
                }
            }
        }

        List<RigJoint> joints = new ArrayList<>(parts.size() + boneList.size());
        for (int i = 0; i < parts.size(); i++) {
            RigModel.PartSpec p = parts.get(i);
            joints.add(RigJoint.part(p.id(), p.name(), parentOf(p.parentId(), i, partIndex, boneIndex),
                p.hasGeometry() || skinned[i], p.origin(), p.pos(), p.rotDeg(), p.scale()).withHidden(p.hidden()));
        }
        for (int b = 0; b < boneList.size(); b++) {
            OMOFormat.BoneEntry e = boneList.get(b);
            int self = parts.size() + b;
            joints.add(RigJoint.bone(e.id(), e.name(), parentOf(e.parentBoneId(), self, partIndex, boneIndex),
                skinned[self],
                new Vector3f(e.originX(), e.originY(), e.originZ()),
                new Vector3f(e.posX(), e.posY(), e.posZ()),
                new Vector3f(e.rotX(), e.rotY(), e.rotZ()),
                new Vector3f(e.endpointX(), e.endpointY(), e.endpointZ())));
        }
        if (joints.isEmpty()) {
            joints.add(RigJoint.part("synthetic:root", "root", -1, true, null, null, null, null));
        }
        int[] partJoints = partJointOfVertex == null ? new int[0] : partJointOfVertex.clone();
        for (int v = 0; v < partJoints.length; v++) {
            if (partJoints[v] < 0 || partJoints[v] >= joints.size()) partJoints[v] = 0;
        }
        if (morphs != null && morphs.targetCount() > 0 && morphs.vertexCount() != partJoints.length) {
            throw new IllegalArgumentException("morph targets cover " + morphs.vertexCount() + " vertices, the model has "
                    + partJoints.length);
        }
        return RigModel.of(joints, Math.max(1, parts.size()), partJoints, influences, morphs, null, null);
    }

    /** A parent id resolved across parts and bones; unknown or self = root. */
    private static int parentOf(String parentId, int self, Map<String, Integer> parts, Map<String, Integer> bones) {
        if (parentId == null || parentId.isBlank()) return -1;
        Integer p = parts.get(parentId);
        if (p == null) p = bones.get(parentId);
        return p == null || p == self ? -1 : p;
    }
}
