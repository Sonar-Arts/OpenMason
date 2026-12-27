package com.openmason.engine.modeling.uv;

import com.openmason.engine.modeling.core.NativeModel;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.util.ArrayList;
import java.util.Collection;
import java.util.Collections;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

/**
 * Which material, and which rectangle of its texture, each face shows, and the materials. A view of the native model
 * document ({@link NativeModel}), either of its own or of an {@link com.openmason.engine.modeling.EditableModel}'s; edits of
 * the mesh keep the mappings in step there.
 *
 * <p>The default material ({@link MaterialDefinition#DEFAULT}, ID 0) is always registered. A change here is seen in the
 * render mesh at the next derivation.
 */
public final class FaceTextureManager implements IFaceTextureManager {

    private static final Logger logger = LoggerFactory.getLogger(FaceTextureManager.class);

    private final NativeModel model;

    // Copies of what was last read; `epoch` says from when. Lookups come once per face, often between writes, so a write here
    // goes into them too. The lists (null = ask again) have an order of their own.
    private final Map<Integer, FaceTextureMapping> mappings = new HashMap<>();
    private final Map<Integer, MaterialDefinition> materials = new HashMap<>();
    private List<FaceTextureMapping> mappingList = List.of();
    private List<MaterialDefinition> materialList = List.of();
    private long epoch = -1;

    public FaceTextureManager() {
        this(new NativeModel(true));
    }

    /** The textures of a model document. */
    public FaceTextureManager(NativeModel model) {
        this.model = model;
    }

    /** The document behind this view. */
    public NativeModel nativeModel() {
        return model;
    }

    private void refresh() {
        if (epoch == model.texturesEpoch()) return;
        epoch = model.texturesEpoch();
        mappingList = Collections.unmodifiableList(model.mappings());
        materialList = Collections.unmodifiableList(model.materials());
        mappings.clear();
        for (FaceTextureMapping m : mappingList) mappings.put(m.faceId(), m);
        materials.clear();
        for (MaterialDefinition m : materialList) materials.put(m.materialId(), m);
    }

    /** Makes a change to the document and the same one to the copies. */
    private void write(Runnable change, Runnable copies) {
        refresh();
        change.run();
        copies.run();
        epoch = model.texturesEpoch();
    }

    // ── Face mapping operations ──────────────────────────────────────────

    @Override
    public void setFaceMapping(FaceTextureMapping mapping) {
        if (mapping == null) {
            throw new IllegalArgumentException("mapping must not be null");
        }
        setFaceMappings(List.of(mapping));
    }

    /** {@link #setFaceMapping} for many faces. */
    public void setFaceMappings(Collection<FaceTextureMapping> changed) {
        write(() -> model.mapFaces(changed), () -> {
            for (FaceTextureMapping m : changed) mappings.put(m.faceId(), complete(m));
            mappingList = null;
        });
    }

    /** As the document keeps it: no region is the whole texture, no rotation is none. */
    private static FaceTextureMapping complete(FaceTextureMapping m) {
        if (m.uvRegion() != null && m.uvRotation() != null) return m;
        return new FaceTextureMapping(m.faceId(), m.materialId(),
            m.uvRegion() != null ? m.uvRegion() : FaceTextureMapping.FULL_REGION,
            m.uvRotation() != null ? m.uvRotation() : FaceTextureMapping.UVRotation.NONE, m.autoResize(), m.authoredUVs());
    }

    @Override
    public FaceTextureMapping getFaceMapping(int faceId) {
        refresh();
        return mappings.get(faceId);
    }

    @Override
    public boolean hasFaceMapping(int faceId) {
        return getFaceMapping(faceId) != null;
    }

    @Override
    public void removeFaceMapping(int faceId) {
        write(() -> model.unmapFace(faceId), () -> {
            mappings.remove(faceId);
            mappingList = null;
        });
    }

    // ── Material operations ──────────────────────────────────────────────

    @Override
    public void registerMaterial(MaterialDefinition material) {
        if (material == null) {
            throw new IllegalArgumentException("material must not be null");
        }
        write(() -> model.setMaterial(material), () -> {
            materials.put(material.materialId(), material);
            materialList = null;
        });
        logger.debug("Registered material: {} (ID {})", material.name(), material.materialId());
    }

    @Override
    public MaterialDefinition getMaterial(int materialId) {
        refresh();
        return materials.get(materialId);
    }

    @Override
    public boolean hasMaterial(int materialId) {
        return getMaterial(materialId) != null;
    }

    @Override
    public void removeMaterial(int materialId) {
        if (!model.removeMaterial(materialId) && materialId == MaterialDefinition.DEFAULT.materialId()) {
            logger.warn("Cannot remove the default material (ID {})", materialId);
        }
    }

    // ── Face operation integration ───────────────────────────────────────

    @Override
    public void assignDefaultMapping(int faceId, int materialId) {
        assignDefaultMappings(new int[] {faceId}, new int[] {materialId});
    }

    /** {@link #assignDefaultMapping} for many faces: {@code materialIds[i]} for {@code faceIds[i]}. */
    public void assignDefaultMappings(int[] faceIds, int[] materialIds) {
        write(() -> {
            int unknown = model.mapWhole(faceIds, materialIds);
            if (unknown > 0) {
                logger.warn("{} of {} face(s) got the default material: theirs is not registered", unknown, faceIds.length);
            }
        }, () -> {
            for (int i = 0; i < faceIds.length; i++) {
                int material = materials.containsKey(materialIds[i]) ? materialIds[i] : MaterialDefinition.DEFAULT.materialId();
                mappings.put(faceIds[i], FaceTextureMapping.defaultMapping(faceIds[i], material));
            }
            mappingList = null;
        });
    }

    @Override
    public void propagateSplitUV(int parentFaceId, int childFaceIdA, int childFaceIdB,
                                 float t, boolean horizontal) {
        model.splitMapping(parentFaceId, childFaceIdA, childFaceIdB, t, horizontal);
    }

    // ── Queries ──────────────────────────────────────────────────────────

    @Override
    public Map<Integer, List<Integer>> getFaceIdsByMaterial() {
        Map<Integer, List<Integer>> grouped = new HashMap<>();
        for (FaceTextureMapping m : getAllMappings()) {
            grouped.computeIfAbsent(m.materialId(), k -> new ArrayList<>()).add(m.faceId());
        }
        grouped.replaceAll((material, faces) -> Collections.unmodifiableList(faces));
        return Collections.unmodifiableMap(grouped);
    }

    /** As they are now, in the order files list them. */
    @Override
    public Collection<FaceTextureMapping> getAllMappings() {
        refresh();
        if (mappingList == null) mappingList = Collections.unmodifiableList(model.mappings());
        return mappingList;
    }

    /** As they are now, in the order files list them. */
    @Override
    public Collection<MaterialDefinition> getAllMaterials() {
        refresh();
        if (materialList == null) materialList = Collections.unmodifiableList(model.materials());
        return materialList;
    }

    @Override
    public int getFaceMappingCount() {
        return getAllMappings().size();
    }

    @Override
    public int getMaterialCount() {
        return getAllMaterials().size();
    }

    // ── Bulk operations ───────────────────────────────────────────────────

    @Override
    public void remapFaceIds(Map<Integer, Integer> oldToNew) {
        if (oldToNew != null && !oldToNew.isEmpty()) model.renumberMappings(oldToNew);
    }

    @Override
    public void clear() {
        model.clearTextures();
    }
}
