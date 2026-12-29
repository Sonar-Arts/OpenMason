package com.openmason.main.systems.scene;

import com.openmason.engine.format.omsc.OMSCFormat;
import com.openmason.engine.modeling.ModelBounds;
import com.openmason.engine.rendering.viewer.camera.ViewerCamera;
import com.openmason.engine.rendering.viewer.scene.ModelInstance;
import org.joml.Vector3f;

import java.util.List;
import java.util.Objects;

/**
 * How the open scene is looked at: the camera and display switches its file records. Nothing draws them here - the C++ editor
 * does - but {@code scene_focus} turns the camera, and a save must not lose what the file had.
 */
public final class SceneLook {

    private final SceneDocument document;
    private final SceneSelectionState selection;
    private final ViewerCamera camera = new ViewerCamera();
    private boolean grid = true;
    private boolean axes = true;
    private boolean unrendered;
    private boolean snap;
    private float snapIncrement = 0.25f;

    public SceneLook(SceneDocument document, SceneSelectionState selection) {
        this.document = Objects.requireNonNull(document, "document");
        this.selection = Objects.requireNonNull(selection, "selection");
    }

    /** Frame the camera on these instances, or on the whole scene when there are none. */
    public void focusOn(List<ModelInstance> instances) {
        ModelBounds bounds = document.scene().worldBounds();
        if (!instances.isEmpty()) {
            Vector3f min = new Vector3f(Float.MAX_VALUE);
            Vector3f max = new Vector3f(-Float.MAX_VALUE);
            for (ModelInstance instance : instances) {
                ModelBounds b = instance.worldBounds();
                min.min(b.min());
                max.max(b.max());
            }
            bounds = new ModelBounds(min, max, new Vector3f(min).add(max).mul(0.5f), new Vector3f(max).sub(min));
        }
        camera.setTarget(bounds.center());
        camera.setDistance(Math.max(bounds.maxExtent(), 0.5f) * 3.0f);
    }

    /** The camera as the file format records it. */
    public OMSCFormat.CameraState captureCameraState() {
        Vector3f target = camera.getTarget();
        return new OMSCFormat.CameraState(
                camera.getCameraMode().name(),
                camera.getDistance(), camera.getPitch(), camera.getYaw(), camera.getFov(),
                target.x, target.y, target.z);
    }

    /** Restore a saved camera; unknown modes fall back to arcball. */
    public void applyCameraState(OMSCFormat.CameraState state) {
        try {
            camera.setCameraMode(ViewerCamera.CameraMode.valueOf(state.mode()));
        } catch (IllegalArgumentException e) {
            camera.setCameraMode(ViewerCamera.CameraMode.ARCBALL);
        }
        camera.setTarget(new Vector3f(state.targetX(), state.targetY(), state.targetZ()));
        camera.setDistance(state.distance());
        camera.setPitch(state.pitch());
        camera.setYaw(state.yaw());
        if (state.fov() > 0) {
            camera.setFov(state.fov());
        }
    }

    /** The display switches as the file format records them. */
    public OMSCFormat.ViewportState captureViewportState() {
        return new OMSCFormat.ViewportState(0, 0, grid, axes, unrendered, false, !selection.isEmpty(), snap, snapIncrement);
    }

    public void applyViewportState(OMSCFormat.ViewportState state) {
        grid = state.gridVisible();
        axes = state.axesVisible();
        unrendered = state.unrenderedMode();
        snap = state.gridSnappingEnabled();
        if (state.gridSnappingIncrement() > 0) {
            snapIncrement = state.gridSnappingIncrement();
        }
    }
}
