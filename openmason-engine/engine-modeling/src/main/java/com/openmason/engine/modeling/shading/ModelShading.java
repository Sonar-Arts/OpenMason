package com.openmason.engine.modeling.shading;

import com.openmason.engine.format.omo.CendaShadingStore;
import com.openmason.engine.format.omo.OMOFormat;
import com.openmason.engine.format.omo.OmoDocument;
import com.openmason.engine.modeling.core.NativeModel;
import com.openmason.engine.modeling.parts.MeshRange;
import com.openmason.engine.modeling.parts.ModelPartDescriptor;

import java.lang.foreign.MemorySegment;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.Objects;
import java.util.function.Supplier;

/**
 * The editable model's smooth shading. The native model document owns one shading store per part; this class resolves
 * part ids and marshals edits and queries to it.
 */
public final class ModelShading {

    /** Store key of faces no part owns (a partless model). */
    public static final String UNOWNED = "";

    /** A part's face id range in the render mesh. */
    public record PartSpan(String partId, int faceStart, int faceCount) {
    }

    /** Per-key shading summary. */
    public record Summary(String key, int faces, int smoothFaces, int sharpEdges, int customNormals,
                          float autoSmoothDegrees) {
    }

    private final NativeModel model;
    private final Supplier<List<PartSpan>> spans;

    /**
     * @param model the native model document
     * @param spans the parts' current face ranges, used to answer {@link #keyOfFace(int)}
     */
    public ModelShading(NativeModel model, Supplier<List<PartSpan>> spans) {
        this.model = Objects.requireNonNull(model, "model");
        this.spans = spans;
    }

    /** True when the native model and shading store are usable. */
    public static boolean isAvailable() {
        return NativeModel.isAvailable() && CendaShadingStore.isAvailable();
    }

    /** The store of a key, or null when it has none. */
    public CendaShadingStore existingStore(String key) {
        int part = partIndex(key);
        return part == -2 ? null : storeAt(part);
    }

    /** Store keys (part ids, {@link #UNOWNED}) that currently own faces of the mesh. */
    public List<String> keys() {
        List<String> out = new ArrayList<>();
        for (NativeModel.ShadingSummary s : model.shadingSummary()) {
            if (s.faces() > 0) out.add(s.key());
        }
        return out;
    }

    /** The store key that owns a global face id. */
    public String keyOfFace(int faceId) {
        PartSpan owner = owner(sortedSpans(currentSpans()), faceId);
        return owner == null ? UNOWNED : owner.partId();
    }

    /** Shade faces (global face ids) smooth or flat. */
    public void setSmooth(int[] globalFaceIds, boolean smooth) {
        model.shadeFaces(globalFaceIds, smooth);
    }

    /** Shade every face of the keys (null = every key) smooth or flat. */
    public void setSmoothAll(List<String> keys, boolean smooth) {
        model.shadeParts(partIndices(keys), smooth);
    }

    /** Shade Auto Smooth: the selected faces become smooth and their parts get the angle ({@code <= 0} = off). */
    public void setAutoSmooth(List<String> keys, int[] globalFaceIds, float degrees) {
        model.shadeAuto(partIndices(keys), globalFaceIds, degrees);
    }

    /**
     * Marks or clears sharp edges given as positions: {@code edges} holds 6 floats per edge (a.xyz, b.xyz) in model
     * space. Null keys select every key that owns faces.
     */
    public void markSharp(List<String> keys, float[] edges, boolean sharp) {
        if (edges == null || edges.length < 6) return;
        model.markSharp(partIndices(keys), edges, sharp);
    }

    /** Clears every sharp edge of the keys (null = all). */
    public void clearAllSharp(List<String> keys) {
        model.clearSharp(partIndices(keys));
    }

    /** Clears the custom normals of faces (global ids; null = every face of the keys, null keys = all). */
    public void clearCustomNormals(List<String> keys, int[] globalFaceIds) {
        model.clearCustomNormals(partIndices(keys), globalFaceIds);
    }

    /** Per-key summary of every key that owns faces or holds shading. */
    public List<Summary> summary() {
        List<Summary> out = new ArrayList<>();
        for (NativeModel.ShadingSummary s : model.shadingSummary()) {
            out.add(new Summary(s.key(), s.faces(), s.smoothFaces(), s.sharpEdges(), s.customNormals(),
                s.autoSmoothDegrees()));
        }
        return out;
    }

    /** True when any native store holds shading. */
    public boolean hasShading() {
        for (NativeModel.ShadingSummary s : model.shadingSummary()) {
            if (s.part() == -2 || s.smoothFaces() > 0 || s.sharpEdges() > 0 || s.customNormals() > 0
                    || s.autoSmoothDegrees() != 0f) {
                return true;
            }
            if (s.part() >= -1) {
                CendaShadingStore store = storeAt(s.part());
                if (store != null && !store.isEmpty()) return true;
            }
        }
        return false;
    }

    /** The render mesh's corner normals, or null when everything is flat. */
    public short[] cornerNormals() {
        return model.cornerNormals().values();
    }

    /** Clears every native shading store. */
    public void clear() {
        model.clearShading();
    }

    /** Replaces the native shading with the shading of a loaded file. */
    public void load(OMOFormat.MeshData saved, List<OMOFormat.PartEntry> entries, OMOFormat.ShadingData shading,
                     String fallbackKey) {
        clear();
        if (shading == null || shading.isEmpty() || saved == null) return;
        try (OmoDocument doc = OmoDocument.create()) {
            doc.setMesh(saved);
            if (entries != null && !entries.isEmpty()) doc.setParts(entries);
            doc.setShading(shading);
            int fallback = entries == null || entries.isEmpty()
                ? partIndex(fallbackKey != null ? fallbackKey : UNOWNED) : -1;
            if (fallback == -2) return;
            model.shadingLoad(doc, fallback);
        }
    }

    /** The shading section in the layout an OMO is written in. */
    public OMOFormat.ShadingData toSavedLayout(OMOFormat.MeshData saved, List<OMOFormat.PartEntry> entries) {
        if (saved == null) return null;
        try (OmoDocument doc = OmoDocument.create()) {
            doc.setMesh(saved);
            if (entries != null && !entries.isEmpty()) doc.setParts(entries);
            return model.shadingSave(doc);
        }
    }

    private CendaShadingStore storeAt(int part) {
        MemorySegment h = model.partShading(part);
        return h.equals(MemorySegment.NULL) ? null : CendaShadingStore.borrowed(h);
    }

    private int partIndex(String key) {
        return partIndex(key, model.parts());
    }

    private static int partIndex(String key, List<ModelPartDescriptor> parts) {
        if (UNOWNED.equals(key)) return -1;
        for (int i = 0; i < parts.size(); i++) {
            if (parts.get(i).id().equals(key)) return i;
        }
        return -2;
    }

    /** Null = every part; unknown keys are left out, as they own no faces in the old view. */
    private int[] partIndices(List<String> keys) {
        if (keys == null) return null;
        List<ModelPartDescriptor> parts = model.parts();
        int[] out = new int[keys.size()];
        int n = 0;
        for (String key : keys) {
            int part = partIndex(key, parts);
            if (part >= -1) out[n++] = part;
        }
        return n == out.length ? out : Arrays.copyOf(out, n);
    }

    private List<PartSpan> currentSpans() {
        List<PartSpan> result = spans != null ? spans.get() : null;
        if (result != null) return result;
        List<PartSpan> out = new ArrayList<>();
        for (ModelPartDescriptor part : model.parts()) {
            MeshRange range = part.meshRange();
            if (range != null) out.add(new PartSpan(part.id(), range.faceStart(), range.faceCount()));
        }
        return out;
    }

    private static List<PartSpan> sortedSpans(List<PartSpan> spans) {
        List<PartSpan> sorted = new ArrayList<>(spans);
        sorted.sort((a, b) -> Integer.compare(a.faceStart(), b.faceStart()));
        return sorted;
    }

    /** The span with the greatest faceStart <= faceId (ties: the later one with faces), or null. */
    private static PartSpan owner(List<PartSpan> sorted, int faceId) {
        PartSpan best = null;
        for (PartSpan s : sorted) {
            if (s.faceStart() > faceId) break;
            if (best == null || s.faceStart() > best.faceStart() || s.faceCount() > 0) best = s;
        }
        return best;
    }
}
