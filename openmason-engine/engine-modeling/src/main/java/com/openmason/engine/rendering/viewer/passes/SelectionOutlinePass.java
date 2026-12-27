package com.openmason.engine.rendering.viewer.passes;

import com.openmason.engine.modeling.ModelBounds;
import com.openmason.engine.rendering.debug.DebugStyle;
import com.openmason.engine.rendering.viewer.ViewerFrame;
import com.openmason.engine.rendering.viewer.ViewerPass;
import com.openmason.engine.rendering.viewer.ViewerPassOrder;
import com.openmason.engine.rendering.viewer.scene.ModelInstance;
import org.joml.Vector3f;

import java.util.List;
import java.util.function.Supplier;

/**
 * Draws a wire box around each selected instance so the selection reads without the
 * gizmo — which only ever marks the primary.
 *
 * <p>Boxes are the instances' world-space AABBs, seen through everything so an
 * instance hidden behind another is still findable. They go to the viewer's debug shapes.
 */
public final class SelectionOutlinePass implements ViewerPass {

    private static final DebugStyle PRIMARY = DebugStyle.of(1.0f, 0.62f, 0.15f, 0.9f).seenThrough();
    private static final DebugStyle SECONDARY = DebugStyle.of(1.0f, 0.85f, 0.45f, 0.9f).seenThrough();

    private final Supplier<List<ModelInstance>> selected;

    /**
     * @param selected the instances to outline, in selection order — the first is the
     *                 primary and gets the stronger colour
     */
    public SelectionOutlinePass(Supplier<List<ModelInstance>> selected) {
        this.selected = java.util.Objects.requireNonNull(selected, "selected");
    }

    @Override
    public int order() {
        return ViewerPassOrder.CONTENT_OVERLAY;
    }

    @Override
    public String name() {
        return "selection-outline";
    }

    @Override
    public void render(ViewerFrame frame) {
        List<ModelInstance> instances = selected.get();
        if (instances == null) {
            return;
        }
        DebugStyle style = PRIMARY;
        for (ModelInstance instance : instances) {
            if (instance == null || !instance.isVisible()) {
                continue;
            }
            ModelBounds b = instance.worldBounds();
            Vector3f min = b.min();
            Vector3f max = b.max();
            frame.debug().box(min.x, min.y, min.z, max.x, max.y, max.z, style);
            style = SECONDARY;
        }
    }
}
