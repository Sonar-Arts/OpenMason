package com.openmason.engine.rendering.model.draw;

import com.openmason.engine.cenda.NativeApi;
import com.openmason.engine.entity.model.EntityFace;
import com.openmason.engine.entity.model.EntityGeometry;
import com.openmason.engine.entity.model.EntityPart;
import com.openmason.engine.format.omo.MaskPlan;
import com.openmason.engine.rendering.model.IndexedDrawBatch;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.invoke.MethodHandle;
import java.lang.ref.Cleaner;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collection;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.concurrent.ConcurrentHashMap;
import java.util.stream.Collectors;

import static com.openmason.engine.rendering.model.draw.ModelDraw.*;

/**
 * What of an uploaded model is drawn ({@code mmd_plan}): per part, the index ranges and the material of each. Made once a
 * mesh and reused every frame; needs no GL.
 *
 * <p>A part has two lists over the same index buffer: {@link PartBatches#textured()} for the lit pass, whose materials
 * {@link MaterialTextures} resolves at draw time, and {@link PartBatches#untextured()}, every face of the part, for passes
 * that ignore materials (flat colour, wireframe, shadows).
 *
 * <p>A model with vertex groups (OpenMason #172) can be cut down to the ones an appearance shows
 * ({@link #forAppearance}): worked out once per distinct choice.
 */
public final class ModelDrawPlan {

    private static final MethodHandle CREATE = maker("mmd_plan_create", ADDR, I32, I32, I32, ADDR);
    private static final MethodHandle SORTED = maker("mmd_plan_sorted", ADDR, I32, ADDR, ADDR);
    private static final MethodHandle DESTROY = destroyer("mmd_plan_destroy");
    private static final MethodHandle PARTS = status("mmd_plan_parts", ADDR);
    private static final MethodHandle MASK = status("mmd_plan_mask", ADDR, ADDR, I32, ADDR, I32);
    private static final MethodHandle BATCHES = status("mmd_plan_batches", ADDR, I32, I32, I32, ADDR, I32);
    private static final MethodHandle MATERIALS = status("mmd_plan_materials", ADDR, ADDR, I32);
    private static final MethodHandle RANGES = status("mmd_plan_ranges", ADDR, I32, ADDR, I32, ADDR, I32);

    private static final Cleaner CLEANER = Cleaner.create();
    private static final PartBatches EMPTY_PART = new PartBatches(List.of(), List.of());

    /** The batches one part draws, in authored order. */
    public record PartBatches(List<IndexedDrawBatch> textured, List<IndexedDrawBatch> untextured) {
        public PartBatches {
            textured = List.copyOf(textured);
            untextured = List.copyOf(untextured);
        }
    }

    /** The native plan and what every view of it shares. */
    private static final class Shared {
        final MemorySegment ptr;
        final MaskPlan mask;
        final int parts;
        final int[] materials;
        /** A handful per model: one for each distinct outfit. */
        final Map<ModelAppearance.GroupMask, ModelDrawPlan> byGroups = new ConcurrentHashMap<>();
        final Map<Integer, ModelDrawPlan> views = new ConcurrentHashMap<>();

        Shared(MemorySegment ptr, MaskPlan mask) {
            this.ptr = ptr;
            this.mask = mask;
            CLEANER.register(this, () -> destroy(ptr));
            try (Arena arena = Arena.ofConfined()) {
                parts = check((int) PARTS.invokeExact(ptr));
                int n = check((int) MATERIALS.invokeExact(ptr, MemorySegment.NULL, 0));
                MemorySegment out = arena.allocate(I32, Math.max(1, n));
                check((int) MATERIALS.invokeExact(ptr, out, n));
                materials = Arrays.copyOf(out.toArray(I32), n);
            } catch (Throwable t) {
                throw NativeApi.rethrow(t);
            }
        }

        private static void destroy(MemorySegment ptr) {
            try {
                DESTROY.invokeExact(ptr);
            } catch (Throwable t) {
                throw NativeApi.rethrow(t);
            }
        }
    }

    private final Shared shared;
    /** The native number of this view: 0 = everything. */
    private final int mask;
    private final PartBatches[] parts;
    private int[] wholeModel;

    private ModelDrawPlan(Shared shared, int mask) {
        this.shared = shared;
        this.mask = mask;
        this.parts = new PartBatches[shared.parts];
    }

    // ---- making one ----

    /**
     * Plan for an entity model: one entry per {@link EntityPart}, faces in authored order (never sorted: coplanar and
     * transparent faces keep theirs), neighbours merged. A face whose material has no image is left out of the lit pass.
     *
     * @throws IllegalArgumentException if a face's index range exceeds the mesh
     */
    public static ModelDrawPlan of(EntityGeometry geometry) {
        API.require();
        List<EntityPart> parts = geometry.parts();
        int count = 0;
        for (EntityPart part : parts) count += part.faces().size();
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment faces = arena.allocate(20L * Math.max(1, count), 4);
            long at = 0;
            for (int p = 0; p < parts.size(); p++) {
                for (EntityFace face : parts.get(p).faces()) {
                    faces.set(I32, at, p);
                    faces.set(I32, at + 4, face.materialId());
                    faces.set(I32, at + 8, face.indexStart());
                    faces.set(I32, at + 12, face.indexCount());
                    faces.set(I32, at + 16, geometry.materials().containsKey(face.materialId()) ? 1 : 0);
                    at += 20;
                }
            }
            MaskPlan mask = geometry.maskPlan();
            MemorySegment ptr = made((MemorySegment) CREATE.invokeExact(faces, count, parts.size(),
                geometry.indices().length, handle(mask)));
            return new ModelDrawPlan(new Shared(ptr, mask), 0);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** Result of {@link #materialSorted}: the reordered index buffer and its single-part plan. */
    public record Sorted(int[] indices, ModelDrawPlan plan) {
    }

    /**
     * Single-part plan for a triangle soup whose triangles each carry a material key (an editable model: one key per
     * face). Triangles are grouped by key in order of first appearance, keeping their order inside a group, so a model
     * with {@code n} materials draws in {@code n} batches. The index buffer returned is the one to upload.
     *
     * @param indices      triangle indices ({@code 3 * triangleCount})
     * @param triangleKeys material key per triangle
     */
    public static Sorted materialSorted(int[] indices, int[] triangleKeys) {
        int corners = indices == null ? 0 : indices.length;
        if (corners % 3 != 0) throw new IllegalArgumentException("Index count is not a multiple of 3: " + corners);
        int triangles = corners / 3;
        if (triangles > 0 && (triangleKeys == null || triangleKeys.length < triangles)) {
            throw new IllegalArgumentException("Need one material key per triangle: "
                + (triangleKeys == null ? 0 : triangleKeys.length) + " < " + triangles);
        }
        int[] order = new int[triangles];
        ModelDrawPlan plan = sorted(triangleKeys, triangles, null, order);
        int[] sorted = new int[corners];
        for (int slot = 0; slot < triangles; slot++) System.arraycopy(indices, order[slot] * 3, sorted, slot * 3, 3);
        return new Sorted(sorted, plan);
    }

    /** {@code order[slot]} = the input triangle {@link #materialSorted} puts at triangle {@code slot}. */
    public static int[] materialSortOrder(int[] triangleKeys, int triangleCount) {
        int[] order = new int[triangleCount];
        sorted(triangleKeys, triangleCount, null, order);
        return order;
    }

    private static ModelDrawPlan sorted(int[] keys, int triangles, MaskPlan mask, int[] order) {
        API.require();
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment in = arena.allocate(I32, Math.max(1, triangles)), out = arena.allocate(I32, Math.max(1, triangles));
            if (triangles > 0) MemorySegment.copy(keys, 0, in, I32, 0, triangles);
            MemorySegment ptr = made((MemorySegment) SORTED.invokeExact(in, triangles, handle(mask), out));
            if (order != null) MemorySegment.copy(out, I32, 0, order, 0, triangles);
            return new ModelDrawPlan(new Shared(ptr, mask), 0);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /**
     * This single-part plan with vertex groups: {@code mask} is over the index buffer {@link #materialSorted} returned,
     * its keys the materials, and its reordered indices are the ones to upload (no triangle leaves its batch). The caller
     * keeps owning it, and it must live as long as the plan draws.
     */
    public ModelDrawPlan withMaskPlan(MaskPlan mask) {
        if (shared.parts != 1) throw new IllegalStateException("only a material-sorted plan takes its groups later");
        List<IndexedDrawBatch> batches = forPart(0).textured();
        API.require();
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment faces = arena.allocate(20L * Math.max(1, batches.size()), 4);
            int end = 0;
            for (int i = 0; i < batches.size(); i++) {
                IndexedDrawBatch b = batches.get(i);
                faces.set(I32, i * 20L + 4, b.materialId());
                faces.set(I32, i * 20L + 8, b.indexStart());
                faces.set(I32, i * 20L + 12, b.indexCount());
                faces.set(I32, i * 20L + 16, 1);
                end = Math.max(end, b.indexStart() + b.indexCount());
            }
            MemorySegment ptr = made((MemorySegment) CREATE.invokeExact(faces, batches.size(), 1, end, handle(mask)));
            return new ModelDrawPlan(new Shared(ptr, mask), 0);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    // ---- what it draws ----

    /**
     * The plan to draw for {@code appearance}: this one when the model has no vertex groups or the appearance hides and
     * keeps none, else the same one for the same {@link ModelAppearance#groupMask()} every time.
     */
    public ModelDrawPlan forAppearance(ModelAppearance appearance) {
        if (shared.mask == null || appearance == null) return this;
        ModelAppearance.GroupMask groups = appearance.groupMask();
        if (groups == null) return this;
        ModelDrawPlan plan = shared.byGroups.get(groups);
        if (plan != null) return plan;
        synchronized (shared) {
            shared.mask.nativeHandle(); // throws when it was closed under us
            int view;
            try (Arena arena = Arena.ofConfined()) {
                view = check((int) MASK.invokeExact(shared.ptr, names(arena, groups.hidden()), groups.hidden().size(),
                    names(arena, groups.kept()), groups.kept().size()));
            } catch (Throwable t) {
                throw NativeApi.rethrow(t);
            }
            plan = shared.views.computeIfAbsent(view, v -> new ModelDrawPlan(shared, v));
            shared.byGroups.put(groups, plan);
            return plan;
        }
    }

    private static MemorySegment names(Arena arena, Collection<String> names) {
        if (names.isEmpty()) return MemorySegment.NULL;
        MemorySegment out = arena.allocate(ADDR, names.size());
        int i = 0;
        for (String name : names) out.setAtIndex(ADDR, i++, arena.allocateFrom(name));
        return out;
    }

    private static MemorySegment handle(MaskPlan mask) {
        return mask == null ? MemorySegment.NULL : mask.nativeHandle();
    }

    /** The vertex-group mask plan the plan's index ranges live in, or null (no vertex groups). */
    public MaskPlan maskPlan() {
        return shared.mask;
    }

    /** Number of parts the plan covers. */
    public int partCount() {
        return shared.parts;
    }

    /** Batches for part {@code index}; an empty entry for an unknown index. */
    public PartBatches forPart(int index) {
        if (index < 0 || index >= parts.length) return EMPTY_PART;
        PartBatches part = parts[index];
        if (part == null) parts[index] = part = new PartBatches(batches(index, 1), batches(index, 0));
        return part;
    }

    private List<IndexedDrawBatch> batches(int part, int lit) {
        try (Arena arena = Arena.ofConfined()) {
            int n = check((int) BATCHES.invokeExact(shared.ptr, mask, part, lit, MemorySegment.NULL, 0));
            MemorySegment out = arena.allocate(12L * Math.max(1, n), 4);
            check((int) BATCHES.invokeExact(shared.ptr, mask, part, lit, out, n));
            List<IndexedDrawBatch> list = new ArrayList<>(n);
            for (long at = 0; at < 12L * n; at += 12) {
                list.add(new IndexedDrawBatch(out.get(I32, at), out.get(I32, at + 4), out.get(I32, at + 8)));
            }
            return list;
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** Every material id the lit pass can ask for (what needs a texture). */
    public Set<Integer> materialIds() {
        return Arrays.stream(shared.materials).boxed().collect(Collectors.toUnmodifiableSet());
    }

    /** {@link #materialIds} ascending, not to be written to. */
    int[] materials() {
        return shared.materials;
    }

    /**
     * What a pass that looks at no material draws for {@code appearance} (null = everything), a shadow: first index and
     * index count, a pair each, neighbours merged, mostly into one for the whole model. Not to be written to.
     */
    public int[] depthRanges(ModelAppearance appearance) {
        ModelDrawPlan plan = forAppearance(appearance);
        long[] visible = appearance == null ? null : appearance.visibleParts();
        if (visible == null) {
            if (plan.wholeModel == null) plan.wholeModel = plan.ranges(null);
            return plan.wholeModel;
        }
        return plan.ranges(visible);
    }

    private int[] ranges(long[] visible) {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment bits = visible == null ? MemorySegment.NULL : arena.allocate(I64, Math.max(1, visible.length));
            int words = visible == null ? 0 : visible.length;
            if (words > 0) MemorySegment.copy(visible, 0, bits, I64, 0, words);
            int n = check((int) RANGES.invokeExact(shared.ptr, mask, bits, words, MemorySegment.NULL, 0));
            MemorySegment out = arena.allocate(I32, Math.max(1, n * 2L));
            check((int) RANGES.invokeExact(shared.ptr, mask, bits, words, out, n));
            return Arrays.copyOf(out.toArray(I32), n * 2);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    MemorySegment pointer() {
        return shared.ptr;
    }

    int mask() {
        return mask;
    }

    @Override
    public String toString() {
        List<PartBatches> all = new ArrayList<>();
        for (int p = 0; p < shared.parts; p++) all.add(forPart(p));
        return "ModelDrawPlan" + all;
    }
}
