package com.openmason.engine.modeling.parts;

import com.openmason.engine.modeling.ModelPart;
import com.openmason.engine.modeling.core.EditCostStats;
import com.openmason.engine.modeling.core.NativeModel;
import com.openmason.engine.modeling.parts.PartMeshRebuilder.PartGeometry;
import com.openmason.engine.modeling.parts.PartMeshRebuilder.RebuildResult;
import org.joml.Matrix4f;
import org.joml.Vector3f;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.HashMap;
import java.util.LinkedHashMap;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Map;
import java.util.Objects;
import java.util.Optional;
import java.util.Set;
import java.util.UUID;
import java.util.concurrent.CopyOnWriteArrayList;
import java.util.function.Consumer;
import java.util.function.Function;
import java.util.function.IntFunction;

/**
 * The parts of a model: named pieces with a transform, a parent and geometry of their own, baked together into the mesh. A
 * view of the native model document ({@link NativeModel}), either of its own or of an
 * {@link com.openmason.engine.modeling.EditableModel}'s, plus what is only the host's: which parts are selected, and who
 * listens.
 *
 * <p>Any change to a part bakes the visible ones again, except inside a
 * {@linkplain #beginTransformInteraction() transform interaction}. Then listeners are told. Not thread-safe.
 */
public final class ModelPartManager {

    private static final Logger logger = LoggerFactory.getLogger(ModelPartManager.class);

    private final NativeModel model;

    // Copies of what was last read, and the epoch they are from.
    private final Map<String, ModelPartDescriptor> parts = new LinkedHashMap<>();
    private final Map<String, Integer> places = new HashMap<>();
    private long epoch = -1;
    private final Map<String, CachedGeometry> geometry = new HashMap<>();

    private record CachedGeometry(long revision, PartGeometry geometry) {
    }

    private final LinkedHashSet<String> selectedPartIds = new LinkedHashSet<>();
    private final List<IPartChangeListener> listeners = new CopyOnWriteArrayList<>();
    private MeshConsumer meshConsumer;
    private Runnable bakeListener;
    private PartSkinSource partSkinSource;
    private IntFunction<int[]> combinedVertexResolver = i -> new int[] {i};

    /** Parts by themselves: what they are baked into goes to the {@linkplain #setMeshConsumer consumer}. */
    public ModelPartManager() {
        this(new NativeModel(true));
        model.onChange(change -> {
            if (!change.has(NativeModel.BAKED)) return;
            EditCostStats.add(EditCostStats.Span.REBUILD_COMBINED, change.bakeNanos());
            baked();
        });
    }

    /** The parts of a model document. Its owner calls {@link #baked()}. */
    public ModelPartManager(NativeModel model) {
        this.model = model;
    }

    private Map<String, ModelPartDescriptor> parts() {
        if (epoch != model.partsEpoch()) {
            epoch = model.partsEpoch();
            parts.clear();
            places.clear();
            for (ModelPartDescriptor part : model.parts()) {
                places.put(part.id(), places.size());
                parts.put(part.id(), part);
            }
        }
        return parts;
    }

    /** A part's place in the document, or -1. */
    private int place(String id) {
        return parts().containsKey(id) ? places.get(id) : -1;
    }

    // ========== Baking ==========

    /** Receives what the parts were baked into. */
    @FunctionalInterface
    public interface MeshConsumer {
        void accept(RebuildResult result);
    }

    /** Only for parts by themselves; in a model the mesh follows without it. */
    public void setMeshConsumer(MeshConsumer consumer) {
        this.meshConsumer = consumer;
    }

    /** Run after every bake, before anybody else hears of it (null = nobody): the parts' geometry may have changed. */
    public void setBakeListener(Runnable listener) {
        this.bakeListener = listener;
    }

    /** The document baked its parts. */
    public void baked() {
        if (bakeListener != null) {
            try {
                bakeListener.run();
            } catch (RuntimeException e) {
                logger.warn("What follows a bake failed; the mesh is as baked", e);
            }
        }
        if (meshConsumer != null) meshConsumer.accept(lastBake());
    }

    private RebuildResult lastBake() {
        PartGeometry mesh = model.lastBake();
        int[] moved = model.results();
        Map<Integer, Integer> remap = LinkedHashMap.newLinkedHashMap(moved.length / 2);
        for (int i = 0; i < moved.length; i += 2) remap.put(moved[i], moved[i + 1]);
        Map<String, MeshRange> ranges = new LinkedHashMap<>();
        for (ModelPartDescriptor part : parts().values()) {
            if (part.visible()) ranges.put(part.id(), part.meshRange());
        }
        return new RebuildResult(mesh.vertices(), mesh.texCoords() != null ? mesh.texCoords() : new float[0], mesh.indices(),
            mesh.triangleToFaceId() != null ? mesh.triangleToFaceId() : new int[0], ranges, remap);
    }

    /** Bakes the parts as they are now. */
    public void refreshCombinedMesh() {
        model.bake();
    }

    /** Installs the translation behind {@link #resolveCombinedVertex} (null = none needed). */
    public void setCombinedVertexResolver(IntFunction<int[]> resolver) {
        this.combinedVertexResolver = resolver != null ? resolver : (i -> new int[] {i});
    }

    /**
     * The vertices of the baked parts ({@link MeshRange}'s numbers) behind a render corner. A vertex on a seam comes from
     * several parts. Empty = unknown. Exporters that write the render mesh find data kept by part vertex with it (skin
     * weights).
     */
    public int[] resolveCombinedVertex(int liveVertexIndex) {
        return combinedVertexResolver.apply(liveVertexIndex);
    }

    /** Runs an undo or a redo of the document, and tells the listeners when it changed parts. */
    public void restore(Runnable undo) {
        List<ModelPartDescriptor> before = getAllParts();
        undo.run();
        if (selectedPartIds.retainAll(parts().keySet())) tellSelection();
        if (!places(before).equals(places(getAllParts()))) tell(IPartChangeListener::onPartsRebuilt);
    }

    /** Which parts there are, and where: without their ranges, which every edit changes. */
    private static List<List<Object>> places(List<ModelPartDescriptor> parts) {
        return parts.stream().map(p -> Arrays.<Object>asList(p.id(), p.name(), p.transform(), p.parentId(), p.visible(), p.locked()))
            .toList();
    }

    // ========== Query ==========

    public List<ModelPartDescriptor> getAllParts() {
        return List.copyOf(parts().values());
    }

    public Optional<ModelPartDescriptor> getPartById(String id) {
        return Optional.ofNullable(parts().get(id));
    }

    public Optional<ModelPartDescriptor> getPartByName(String name) {
        return parts().values().stream().filter(p -> Objects.equals(p.name(), name)).findFirst();
    }

    /** The part a render corner belongs to. */
    public Optional<ModelPartDescriptor> getPartForVertex(int globalVertexIndex) {
        for (int soupIndex : resolveCombinedVertex(globalVertexIndex)) {
            for (ModelPartDescriptor part : parts().values()) {
                if (part.meshRange() != null && part.meshRange().containsVertex(soupIndex)) return Optional.of(part);
            }
        }
        return Optional.empty();
    }

    public Optional<ModelPartDescriptor> getPartForFace(int faceId) {
        return parts().values().stream().filter(p -> p.meshRange() != null && p.meshRange().containsFace(faceId)).findFirst();
    }

    public int getPartCount() {
        return parts().size();
    }

    public List<ModelPartDescriptor> getChildren(String parentId) {
        return parts().values().stream().filter(p -> Objects.equals(p.parentId(), parentId)).toList();
    }

    /** A part's own geometry (a copy, as it is now), or null if there is no such part. */
    public PartGeometry getPartGeometry(String partId) {
        int place = place(partId);
        if (place < 0) return null;
        long revision = model.geometryRevision(place);
        CachedGeometry cached = geometry.get(partId);
        if (cached == null || cached.revision() != revision) {
            cached = new CachedGeometry(revision, model.geometry(place));
            geometry.keySet().retainAll(parts().keySet());
            geometry.put(partId, cached);
        }
        return cached.geometry();
    }

    // ========== CRUD ==========

    /** Adds a part; without a face hint every triangle is a face. */
    public ModelPartDescriptor addPart(String name, ModelPart part) {
        int[] faces = null;
        if (part.indices() != null) {
            int each = part.trianglesPerFace() != null && part.trianglesPerFace() > 0 ? part.trianglesPerFace() : 1;
            faces = new int[part.indices().length / 3];
            for (int i = 0; i < faces.length; i++) faces[i] = i / each;
        }
        return addPartFromGeometry(name, PartGeometry.of(part.vertices(), part.texCoords(), part.indices(), faces),
            part.origin());
    }

    /** Adds a part whose triangles say which face they belong to. */
    public ModelPartDescriptor addPartFromGeometry(String name, PartGeometry geometry, Vector3f origin) {
        return addPartFromGeometry(null, name, geometry, origin);
    }

    /**
     * {@link #addPartFromGeometry(String, PartGeometry, Vector3f)} with an id of the caller's: files keep theirs, because
     * animation tracks go by them. A taken or blank one is replaced by a new one, a blank name by "Part n".
     *
     * @throws IllegalArgumentException when the geometry contradicts itself; nothing changes then
     */
    public ModelPartDescriptor addPartFromGeometry(String requestedId, String name, PartGeometry geometry, Vector3f origin) {
        String id = requestedId != null && !requestedId.isBlank() && !parts().containsKey(requestedId)
            ? requestedId : newId();
        PartTransform transform = PartTransform.identity(origin != null ? origin : new Vector3f());
        model.addPart(new ModelPartDescriptor(id, name, transform, null, true, false), geometry);
        ModelPartDescriptor added = parts().get(id);
        tell(l -> l.onPartAdded(added));
        logger.info("Added part '{}' (id={}, {} vertices, {} faces)", added.name(), id, geometry.vertexCount(),
            geometry.faceCount());
        return added;
    }

    private static String newId() {
        return UUID.randomUUID().toString();
    }

    public Optional<ModelPartDescriptor> duplicatePart(String sourceId) {
        int source = place(sourceId);
        if (source < 0) {
            logger.warn("Cannot duplicate: part not found (id={})", sourceId);
            return Optional.empty();
        }
        String id = newId();
        model.duplicatePart(source, id);
        ModelPartDescriptor added = parts().get(id);
        tell(l -> l.onPartAdded(added));
        return Optional.of(added);
    }

    /** Removes a part. Its children go to its parent, and its faces' texture mappings with it. */
    public boolean removePart(String id) {
        ModelPartDescriptor removed = parts().get(id);
        if (removed == null) {
            logger.warn("Cannot remove: part not found (id={})", id);
            return false;
        }
        List<ModelPartDescriptor> children = getChildren(id);
        model.removePart(place(id));
        selectedPartIds.remove(id);
        for (ModelPartDescriptor child : children) tell(l -> l.onPartParentChanged(child.id(), removed.parentId()));
        tell(l -> l.onPartRemoved(id));
        logger.info("Removed part '{}' (id={})", removed.name(), id);
        return true;
    }

    /** Makes one part of several, each where its own transform puts it. */
    public Optional<ModelPartDescriptor> mergeParts(List<String> partIds, String mergedName) {
        if (partIds == null || partIds.size() < 2 || !partIds.stream().allMatch(id -> place(id) >= 0)) {
            logger.warn("Merge needs two or more parts that exist: {}", partIds);
            return Optional.empty();
        }
        String id = newId();
        model.mergeParts(partIds.stream().mapToInt(this::place).toArray(), id, mergedName);
        partIds.forEach(selectedPartIds::remove);
        ModelPartDescriptor merged = parts().get(id);
        tell(l -> l.onPartsMerged(partIds, merged));
        logger.info("Merged {} parts into '{}' (id={})", partIds.size(), merged.name(), id);
        return Optional.of(merged);
    }

    public Optional<ModelPartDescriptor> renamePart(String id, String newName) {
        if (place(id) < 0) return Optional.empty();
        model.renamePart(place(id), newName);
        return getPartById(id);
    }

    /**
     * Replaces every part, in this order, with one bake. Parents may come after their children.
     *
     * @throws IllegalArgumentException for a missing or duplicate id or geometry that contradicts itself; nothing changes then
     */
    public void replaceAllParts(List<ModelPartDescriptor> descriptors, Map<String, PartGeometry> geometry) {
        model.replaceParts(descriptors, geometry);
        selectedPartIds.clear();
        tell(IPartChangeListener::onPartsRebuilt);
    }

    public void clear() {
        replaceAllParts(List.of(), Map.of());
        logger.info("Cleared all parts");
    }

    /** Replaces every part by one. */
    public ModelPartDescriptor importAsSinglePartFromGeometry(String name, PartGeometry geometry) {
        clear();
        return addPartFromGeometry(name, geometry, new Vector3f());
    }

    // ========== Geometry ==========

    /**
     * Gives a part other geometry (part-local; anything about it may differ).
     *
     * @return false if there is no such part, or it is locked
     * @throws IllegalArgumentException when the geometry contradicts itself
     */
    public boolean replacePartGeometry(String partId, PartGeometry geometry) {
        ModelPartDescriptor part = parts().get(partId);
        return part != null && !part.locked() && geometry != null && model.setGeometry(place(partId), geometry, part.name());
    }

    /**
     * Moves a part-local vertex, and those at the same place with it (corners split for their UVs), so that the part stays
     * closed.
     *
     * @return how many moved; 0 for no such part or vertex, or a locked part
     */
    public int updatePartVertex(String partId, int localVertexIndex, float x, float y, float z) {
        int place = place(partId);
        return place < 0 ? 0 : model.movePartVertex(place, localVertexIndex, x, y, z);
    }

    /** {@link #syncPartVerticesFromWorldPos} for one render corner. */
    public void syncPartVertexFromWorldPos(int globalIndex, Vector3f newWorldPos) {
        syncPartVerticesFromWorldPos(new int[] {globalIndex}, new float[] {newWorldPos.x, newWorldPos.y, newWorldPos.z});
    }

    /**
     * Takes edited render corners back into the parts they come from, so that the next bake keeps the edit. Everything at a
     * vertex's old place in a part moves with it; a vertex on a seam goes back into every part there. Bakes nothing.
     *
     * @param worldPositions {@code x, y, z} per corner, as in the mesh
     */
    public void syncPartVerticesFromWorldPos(int[] globalIndices, float[] worldPositions) {
        if (globalIndices == null || worldPositions == null || globalIndices.length == 0) return;
        model.takeCorners(globalIndices, worldPositions, Math.min(globalIndices.length, worldPositions.length / 3));
    }

    // ========== Transforms ==========

    /** Places a part. A locked part stays, and the same transform changes nothing. */
    public void setPartTransform(String id, PartTransform transform) {
        if (id != null && transform != null) setPartTransformsBatch(Map.of(id, transform));
    }

    /**
     * {@link #setPartTransform} for many parts, with one bake.
     *
     * @return true when a part moved
     */
    public boolean setPartTransformsBatch(Map<String, PartTransform> updates) {
        if (updates == null || updates.isEmpty()) return false;
        List<String> ids = new ArrayList<>();
        List<PartTransform> transforms = new ArrayList<>();
        updates.forEach((id, transform) -> {
            if (transform == null || place(id) < 0) return;
            ids.add(id);
            transforms.add(transform);
        });
        if (ids.isEmpty()) return false;
        int[] moved = model.transformParts(ids.stream().mapToInt(this::place).toArray(), transforms);
        List<ModelPartDescriptor> all = getAllParts();
        for (int place : moved) {
            ModelPartDescriptor part = all.get(place);
            tell(l -> l.onPartTransformChanged(part.id(), part.transform()));
        }
        return moved.length > 0;
    }

    public void translatePart(String id, Vector3f delta) {
        getPartById(id).ifPresent(p -> setPartTransform(id, p.transform().withTranslation(delta)));
    }

    /** @param eulerDelta degrees */
    public void rotatePart(String id, Vector3f eulerDelta) {
        getPartById(id).ifPresent(p -> setPartTransform(id, p.transform().withRotation(eulerDelta)));
    }

    public void scalePart(String id, Vector3f scaleFactors) {
        getPartById(id).ifPresent(p -> setPartTransform(id, p.transform().withScale(scaleFactors)));
    }

    /**
     * Hangs a part from another one, or from something of the host's such as a bone (its id then means something to the
     * {@linkplain #setExternalParentResolver resolver}). Null = from nothing.
     *
     * @return false if it already is, or would end up its own ancestor
     */
    public boolean setPartParent(String id, String parentId) {
        int place = place(id);
        if (place < 0 || !model.attachPart(place, parentId)) {
            logger.debug("Part {} not attached to {}", id, parentId);
            return false;
        }
        tell(l -> l.onPartParentChanged(id, parentId));
        return true;
    }

    /** World matrix of a part through its parents; the identity if there is no such part. */
    public Matrix4f getEffectiveWorldMatrix(String id) {
        int place = place(id);
        return place < 0 ? new Matrix4f() : model.partMatrix(place, false);
    }

    /** World matrices of parents that are no parts; null from it = the part hangs from nothing. It must not change parts. */
    public void setExternalParentResolver(Function<String, Matrix4f> resolver) {
        model.setParents(resolver);
    }

    /** Something parts hang from moved: they are baked again (at the end of an open transform interaction). */
    public void notifyExternalHierarchyChanged() {
        model.parentsMoved(false);
    }

    /** Something parts hang from is posed for display: matrices follow, and nothing is baked. */
    public void notifyExternalPoseChanged() {
        model.parentsMoved(true);
    }

    // ========== Interactions, palette ==========

    /**
     * Until the matching {@link #endTransformInteraction()} (they nest) a moved part changes its matrix and tells its
     * listeners, but bakes nothing; it is drawn through the palette ({@link PartPalette}).
     */
    public void beginTransformInteraction() {
        model.holdParts();
    }

    /** @return true when this was the outermost and something had moved, so that the parts were baked */
    public boolean endTransformInteraction() {
        return model.releaseParts();
    }

    public boolean isTransformInteractionActive() {
        return model.partsState().holds() > 0;
    }

    /** True when something moved and is not baked yet (only inside an interaction). */
    public boolean isBakePending() {
        return model.partsState().pending();
    }

    /** Bakes if a part is not where it was baked (a bake happened while a pose was shown). @return true if it did */
    public boolean rebakeIfStale() {
        return model.bakeIfMoved();
    }

    /** The world matrix a part's vertices were baked with, or null while it is hidden. */
    public Matrix4f getBakedWorldMatrix(String partId) {
        int place = place(partId);
        return place < 0 ? null : model.partMatrix(place, true);
    }

    /** Bakes since creation (diagnostics and tests). */
    public long getRebuildCount() {
        return model.partsState().bakes();
    }

    /** Skins and pose of the skinned preview (null = every part is rigid). */
    public void setPartSkinSource(PartSkinSource source) {
        this.partSkinSource = source;
    }

    public PartSkinSource getPartSkinSource() {
        return partSkinSource;
    }

    // ========== Visibility / Locking ==========

    /** A hidden part keeps its face ids. */
    public void setPartVisible(String id, boolean visible) {
        if (place(id) >= 0) model.showPart(place(id), visible);
    }

    public void setPartLocked(String id, boolean locked) {
        if (place(id) >= 0) model.lockPart(place(id), locked);
    }

    // ========== Selection ==========

    public Set<String> getSelectedPartIds() {
        return Collections.unmodifiableSet(selectedPartIds);
    }

    public boolean isPartSelected(String id) {
        return selectedPartIds.contains(id);
    }

    public void selectPart(String id) {
        if (parts().containsKey(id) && selectedPartIds.add(id)) tellSelection();
    }

    public void deselectPart(String id) {
        if (selectedPartIds.remove(id)) tellSelection();
    }

    public void togglePartSelection(String id) {
        if (!parts().containsKey(id)) return;
        if (!selectedPartIds.remove(id)) selectedPartIds.add(id);
        tellSelection();
    }

    public void selectAllParts() {
        selectedPartIds.addAll(parts().keySet());
        tellSelection();
    }

    public void deselectAllParts() {
        if (selectedPartIds.isEmpty()) return;
        selectedPartIds.clear();
        tellSelection();
    }

    private void tellSelection() {
        Set<String> now = Collections.unmodifiableSet(new LinkedHashSet<>(selectedPartIds));
        tell(l -> l.onPartSelectionChanged(now));
    }

    // ========== Listeners ==========

    public void addPartChangeListener(IPartChangeListener listener) {
        if (listener != null) listeners.add(listener);
    }

    public void removePartChangeListener(IPartChangeListener listener) {
        listeners.remove(listener);
    }

    private void tell(Consumer<IPartChangeListener> what) {
        listeners.forEach(what);
    }
}
