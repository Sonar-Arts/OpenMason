package com.openmason.engine.rendering.model.draw;

import com.openmason.engine.abi.ModelDrawAbi;
import com.openmason.engine.abi.ModelDrawAbi.mmd_face;
import com.openmason.engine.abi.ModelLoadAbi;
import com.openmason.engine.entity.model.EntityGeometry;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.util.Arrays;
import java.util.Collection;
import java.util.Map;
import java.util.concurrent.ConcurrentHashMap;

import static com.openmason.engine.rendering.model.draw.ModelDraw.*;

/**
 * What of an uploaded model is drawn ({@code mmd_plan}): per part, the index ranges and the material of each. The lit pass leaves out
 * faces whose material has no picture; passes that look at no material (flat colour, wireframe, shadows) draw all. Made once a mesh
 * and reused every frame; needs no GL.
 *
 * <p>A model with vertex groups can be cut down to the ones an appearance shows ({@link #forAppearance}): worked out once per
 * distinct choice.
 */
public final class ModelDrawPlan {

    /** The native plan and what every view of it shares. */
    private static final class Shared {
        final MemorySegment ptr;
        /** The model whose vertex groups the native plan reads; null for one made in code. */
        final EntityGeometry model;
        final boolean hasGroups;
        final int parts;
        final int[] materials;
        /** A handful per model: one for each distinct outfit. */
        final Map<ModelAppearance.GroupMask, ModelDrawPlan> byGroups = new ConcurrentHashMap<>();
        final Map<Integer, ModelDrawPlan> views = new ConcurrentHashMap<>();

        Shared(MemorySegment made, EntityGeometry model) {
            ptr = made(made).reinterpret(Arena.ofAuto(), ModelDrawAbi::mmd_plan_destroy);
            this.model = model;
            hasGroups = model != null && !ModelLoadAbi.mml_groups(model.nativeHandle()).equals(MemorySegment.NULL);
            parts = check(ModelDrawAbi.mmd_plan_parts(ptr));
            try (Arena arena = Arena.ofConfined()) {
                int n = check(ModelDrawAbi.mmd_plan_materials(ptr, MemorySegment.NULL, 0));
                MemorySegment out = arena.allocate(I32, n);
                check(ModelDrawAbi.mmd_plan_materials(ptr, out, n));
                materials = out.toArray(I32);
            }
        }
    }

    private final Shared shared;
    /** The native number of this view: 0 = everything. */
    private final int mask;
    private int[] wholeModel;

    private ModelDrawPlan(Shared shared, int mask) {
        this.shared = shared;
        this.mask = mask;
    }

    /** What a loaded model draws, its faces in authored order (coplanar and transparent ones keep theirs), neighbours merged. */
    public static ModelDrawPlan of(EntityGeometry geometry) {
        API.require();
        return new ModelDrawPlan(new Shared(ModelDrawAbi.mmd_plan_model(geometry.nativeHandle()), geometry), 0);
    }

    /** One part that draws all of {@code indexCount} indices in the material 0. */
    public static ModelDrawPlan whole(int indexCount) {
        API.require();
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment face = mmd_face.allocate(arena);
            mmd_face.set_count(face, indexCount);
            mmd_face.set_lit(face, 1);
            return new ModelDrawPlan(new Shared(ModelDrawAbi.mmd_plan_create(face, 1, 1, indexCount, MemorySegment.NULL), null), 0);
        }
    }

    /**
     * The plan to draw for {@code appearance}: this one when the model has no vertex groups or the appearance hides and
     * keeps none, else the same one for the same {@link ModelAppearance#groupMask()} every time.
     */
    public ModelDrawPlan forAppearance(ModelAppearance appearance) {
        if (!shared.hasGroups || appearance == null) return this;
        ModelAppearance.GroupMask groups = appearance.groupMask();
        if (groups == null) return this;
        ModelDrawPlan plan = shared.byGroups.get(groups);
        if (plan != null) return plan;
        synchronized (shared) {
            int view;
            try (Arena arena = Arena.ofConfined()) {
                view = check(ModelDrawAbi.mmd_plan_mask(shared.ptr, names(arena, groups.hidden()), groups.hidden().size(),
                    names(arena, groups.kept()), groups.kept().size()));
            }
            plan = view == mask ? this : shared.views.computeIfAbsent(view, v -> new ModelDrawPlan(shared, v));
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

    /** Number of parts the plan covers. */
    public int partCount() {
        return shared.parts;
    }

    /** The materials the lit pass asks for, ascending. Not to be written to. */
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
            int n = check(ModelDrawAbi.mmd_plan_ranges(shared.ptr, mask, bits, words, MemorySegment.NULL, 0));
            MemorySegment out = arena.allocate(I32, Math.max(1, n * 2L));
            check(ModelDrawAbi.mmd_plan_ranges(shared.ptr, mask, bits, words, out, n));
            return Arrays.copyOf(out.toArray(I32), n * 2);
        }
    }

    MemorySegment pointer() {
        return shared.ptr;
    }

    int mask() {
        return mask;
    }
}
